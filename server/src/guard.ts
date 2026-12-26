// Browsers on the LAN can be tricked into calling this service: DNS rebinding (Host) and
// cross-site requests (Origin) are refused here.
import { isIP } from 'node:net';

const HOST = /^(\[[0-9a-f:.]+\]|[a-z0-9._-]+)(?::\d{1,5})?$/;

export function hostAllowed(host: string | undefined, extra: string[] = []): boolean {
  const match = HOST.exec(host?.toLowerCase() ?? '');
  if (!match) return false;
  const name = match[1].replace(/^\[|\]$/g, '');
  return (
    isIP(name) !== 0 ||
    name === 'localhost' ||
    name.endsWith('.local') ||
    name.endsWith('.ts.net') ||
    extra.includes(name)
  );
}

/** Browsers always send Origin on WebSocket and cross-site POST; other clients may omit it. */
export function originAllowed(origin: string | undefined, host: string): boolean {
  if (origin === undefined) return true;
  try {
    return new URL(origin).host === host.toLowerCase();
  } catch {
    return false;
  }
}
