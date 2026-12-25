// The Pi bridge as a child process, with a script standing in for the C++ program:
// starting late, failing with a reason, going away and coming back, and what is
// never written to it.

import { after, test } from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';

import { ReceiverBridge } from './receiver.ts';

const dir = await fs.mkdtemp(path.join(os.tmpdir(), 'orcsdr-bridge-'));
after(() => fs.rm(dir, { recursive: true, force: true }));
delete process.env.ORCSDR_PI_BRIDGE_ARGS;

// Logs every line it is sent. "ppm=99" unplugs its dongle: it exits like the real one.
const script = path.join(dir, 'fake-bridge.mjs');
await fs.writeFile(script, `
import net from 'node:net';
import fs from 'node:fs';
const arg = (name) => process.argv[process.argv.indexOf(name) + 1];
if (fs.existsSync(${JSON.stringify(path.join(dir, 'no-dongle'))})) {
  console.error('orcsdr-pi-bridge: no dongle detected');
  process.exit(1);
}
const status = () => JSON.stringify({ present: true, frequency_hz: 100000000, args: process.argv.slice(2) }) + '\\n\\0';
net.createServer((s) => {
  s.on('error', () => {});
  s.write(status());
  let pending = '';
  s.on('data', (d) => {
    const lines = (pending + d).split('\\n');
    pending = lines.pop();
    for (const l of lines) {
      if (l === 'STATUS?') s.write(status());
      else fs.appendFileSync(${JSON.stringify(path.join(dir, 'log'))}, l + '\\n');
      if (l === 'ppm=99') { console.error('orcsdr-pi-bridge: the receiver stopped streaming'); process.exit(1); }
    }
  });
}).listen(Number(arg('--bridge-port')), '127.0.0.1');
`);

let port = 47_950;
const make = () => new ReceiverBridge({ port: port++, binary: process.execPath, leadingArgs: [script] });
const wait = (ms: number) => new Promise((r) => setTimeout(r, ms));

test('no bias command but the exact word off is ever sent', async () => {
  const bridge = make();
  assert.ok(await bridge.start());
  for (const text of ['bias=on', 'bias=1', 'bias=o', 'bias=On', 'bias=off ', 'bias=offline', ' bias=on', 'bias\n=on', 'BIAS=on', 'bias=off']) {
    bridge.command(text);
  }
  bridge.command('tune=100000000\nbias=on');  // one line: it is a bad tune, not a second command
  assert.ok(await bridge.refreshStatus());
  bridge.stop();
  const log = (await fs.readFile(path.join(dir, 'log'), 'utf8')).trim().split('\n');
  assert.deepEqual(log, ['bias=off', 'tune=100000000bias=on']);
});

test('a bridge that exits says why, and the next start makes a new one', async () => {
  const bridge = make();
  await fs.writeFile(path.join(dir, 'no-dongle'), '');
  const t0 = Date.now();
  await assert.rejects(bridge.start(), /no dongle detected/);
  assert.ok(Date.now() - t0 < 4000, 'did not wait for the whole timeout');
  assert.equal(bridge.running(), false);

  await fs.rm(path.join(dir, 'no-dongle'));
  assert.ok(await bridge.start());
  assert.equal(bridge.running(), true);

  // The dongle goes away while it runs, with a status answer still owed.
  bridge.command('ppm=99');
  assert.equal(await bridge.refreshStatus(3000), null);
  for (let i = 0; i < 100 && bridge.running(); i++) await wait(20);
  assert.equal(bridge.running(), false);
  assert.ok(await bridge.start());
  assert.ok(await bridge.refreshStatus());
  bridge.stop();
});

test('starting twice at once makes one bridge, and a restart carries the new flags', async () => {
  const bridge = make();
  const [a, b] = await Promise.all([bridge.start(), bridge.start()]);
  assert.equal(a, b);
  const status = (await bridge.restart(['--rtl-tcp', 'on'])) as unknown as { args: string[] };
  assert.deepEqual(status.args.slice(-2), ['--rtl-tcp', 'on']);
  // A retry timer firing in the middle of a restart joins it.
  const again = bridge.restart([]);
  void bridge.start();
  assert.ok(!((await again) as unknown as { args: string[] }).args.includes('--rtl-tcp'));
  bridge.stop();
});
