import { createHash } from 'node:crypto';
import { mkdir, readFile, writeFile } from 'node:fs/promises';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { gzipSync } from 'node:zlib';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const dist = path.join(root, 'dist');
const assets = path.join(dist, 'assets');
const output = path.join(root, 'apps/orcsdr-tab5/ui/webapp');

const inputs = [
  { source: path.join(dist, 'index.html'), name: 'index.html.gz', contentType: 'text/html' },
  { source: path.join(assets, 'orcsdr-app.js'), name: 'orcsdr-app.js.gz', contentType: 'application/javascript' },
  { source: path.join(assets, 'index.css'), name: 'index.css.gz', contentType: 'text/css' },
  { source: path.join(assets, 'orcsdr-worker.js'), name: 'orcsdr-worker.js.gz', contentType: 'application/javascript' },
];

await mkdir(output, { recursive: true });
const index = await readFile(inputs[0].source, 'utf8');
for (const required of ['/assets/orcsdr-app.js', '/assets/index.css', '/web_audio.js']) {
  if (!index.includes(required)) throw new Error(`Built index.html is missing required reference: ${required}`);
}
const records = [];
for (const item of inputs) {
  const raw = await readFile(item.source);
  const compressed = gzipSync(raw, { level: 9 });
  await writeFile(path.join(output, item.name), compressed);
  records.push({
    file: item.name,
    content_type: item.contentType,
    raw_bytes: raw.length,
    gzip_bytes: compressed.length,
    sha256: createHash('sha256').update(raw).digest('hex'),
  });
}
console.log('Packaged device web assets:');
for (const item of records) {
  console.log(`  ${item.file}: ${item.raw_bytes} -> ${item.gzip_bytes} bytes (gzip)`);
}
console.log(`Total compressed payload: ${records.reduce((sum, item) => sum + item.gzip_bytes, 0)} bytes`);
