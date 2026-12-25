// Who may talk to the console. It has no password, so two things stand between it
// and a web page open in the same browser:
//
//   Origin  a request that changes something, and every WebSocket, must come from
//           the console's own pages.
//   Host    the name the browser used must be one this computer answers to. A
//           hostile site can point its own name at 127.0.0.1 or a LAN address (DNS
//           rebinding), and then its Origin and Host agree. What it cannot do is
//           make the browser send another name, so its own name is refused here.
//
// An address typed as numbers is always accepted: a page on a numeric address was
// served by that address, so there is no name to rebind.

import net from 'node:net';
import os from 'node:os';
import type { IncomingMessage } from 'node:http';

// The host part of a Host header or an origin, lower case, without port, IPv6
// brackets or a trailing dot. Null when it is not a plain host[:port].
export function hostName(hostHeader: string): string | null {
  const m = /^(\[[0-9a-f:.]+\]|[a-z0-9._-]+)(?::\d{1,5})?$/i.exec(hostHeader.trim());
  if (!m) return null;
  return m[1].replace(/^\[|\]$/g, '').replace(/\.$/, '').toLowerCase();
}

// Extra names from ORCSDR_WEB_HOSTS ("radio.example.org, pi.lan"), for a console
// behind a reverse proxy or a private DNS name.
export function extraHostsFromEnv(env: NodeJS.ProcessEnv = process.env): string[] {
  return (env.ORCSDR_WEB_HOSTS ?? '')
    .split(',')
    .map((h) => hostName(h))
    .filter((h): h is string => h !== null);
}

export function hostAllowed(
  hostHeader: string | undefined,
  extraHosts: readonly string[] = [],
  machineName: string = os.hostname(),
): boolean {
  if (!hostHeader) return false;
  const name = hostName(hostHeader);
  if (name === null) return false;
  if (net.isIP(name) !== 0 || name === 'localhost') return true;
  const machine = machineName.toLowerCase();
  return name === machine || name === `${machine}.local` || extraHosts.includes(name);
}

// No Origin header means no browser page behind the request (curl, the TV app).
export function originAllowed(origin: string | undefined, hostHeader: string | undefined): boolean {
  if (origin === undefined) return true;
  try {
    return new URL(origin).host === (hostHeader ?? '').toLowerCase();
  } catch {
    return false;
  }
}

// Why a request is refused, or null when it is fine. A plain read needs only a
// known Host: the browser already keeps other sites from seeing the answer.
export function refuseRequest(
  req: IncomingMessage,
  extraHosts: readonly string[],
  opts: { upgrade?: boolean } = {},
): string | null {
  if (!hostAllowed(req.headers.host, extraHosts)) {
    return 'host not allowed: use this computer\'s address or name, or list the name in ORCSDR_WEB_HOSTS';
  }
  const readOnly = !opts.upgrade && (req.method === 'GET' || req.method === 'HEAD');
  if (!readOnly && !originAllowed(req.headers.origin, req.headers.host)) return 'origin rejected';
  return null;
}

// The path and query of a request, or null for a target that is not one ("//").
export function requestUrl(req: IncomingMessage): URL | null {
  try {
    return new URL(req.url ?? '/', 'http://localhost');
  } catch {
    return null;
  }
}
