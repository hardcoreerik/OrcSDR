// Who the console answers: the Host names, and the Origin of anything that changes
// something.

import { test } from 'node:test';
import assert from 'node:assert/strict';
import type { IncomingMessage } from 'node:http';

import { extraHostsFromEnv, hostAllowed, hostName, originAllowed, refuseRequest, requestUrl } from './web-guard.ts';

const request = (method: string, headers: Record<string, string>, url = '/') =>
  ({ method, headers, url }) as unknown as IncomingMessage;

test('host names are read without port, brackets or trailing dot', () => {
  assert.equal(hostName('Pi.Local:3000'), 'pi.local');
  assert.equal(hostName('[::1]:3000'), '::1');
  assert.equal(hostName('localhost.'), 'localhost');
  for (const bad of ['', 'a b', 'user@host', 'host/path', 'host:port']) assert.equal(hostName(bad), null, bad);
});

test('addresses, localhost, this machine and listed names are answered; other names are not', () => {
  for (const ok of ['localhost:3000', '127.0.0.1:3000', '192.168.1.50:3000', '[::1]:3000', 'radio-pi:3000', 'radio-pi.local', 'radio.example.org']) {
    assert.ok(hostAllowed(ok, ['radio.example.org'], 'radio-pi'), ok);
  }
  for (const bad of [undefined, 'evil.example:3000', 'localhost.evil.example', '127.0.0.1.evil.example', 'radio-pi.evil.example']) {
    assert.ok(!hostAllowed(bad, ['radio.example.org'], 'radio-pi'), String(bad));
  }
  assert.deepEqual(extraHostsFromEnv({ ORCSDR_WEB_HOSTS: 'Radio.example.org, pi.lan:3000,' }), ['radio.example.org', 'pi.lan']);
  assert.deepEqual(extraHostsFromEnv({}), []);
});

test('a rebound name is refused although its origin and host agree', () => {
  const headers = { host: 'evil.example:3000', origin: 'http://evil.example:3000' };
  assert.match(refuseRequest(request('POST', headers), []) ?? '', /host not allowed/);
  assert.match(refuseRequest(request('GET', headers), []) ?? '', /host not allowed/);
  assert.match(refuseRequest(request('GET', headers), [], { upgrade: true }) ?? '', /host not allowed/);
});

test('another site cannot post or open a socket; the console and curl can', () => {
  const host = '127.0.0.1:3000';
  assert.equal(refuseRequest(request('POST', { host, origin: 'http://127.0.0.1:3000' }), []), null);
  assert.equal(refuseRequest(request('POST', { host }), []), null);
  for (const origin of ['http://evil.example', 'http://127.0.0.1:8080', 'null', '']) {
    assert.equal(refuseRequest(request('POST', { host, origin }), []), 'origin rejected', origin);
    assert.equal(refuseRequest(request('GET', { host, origin }), [], { upgrade: true }), 'origin rejected', origin);
  }
  assert.ok(originAllowed('https://radio.example.org', 'Radio.example.org'));
});

test('a request target that is not a path is null, not an exception', () => {
  assert.equal(requestUrl(request('GET', {}, '//')), null);
  assert.equal(requestUrl(request('GET', {}, '/api/audio/stream?x=1'))?.pathname, '/api/audio/stream');
});
