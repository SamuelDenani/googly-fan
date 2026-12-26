// Mirrors docs/mqtt-contract.md.
export type Speed = 0 | 1 | 2;

export const TOPIC = {
  set: 'home/fan/speed/set',
  state: 'home/fan/speed/state',
  availability: 'home/fan/availability',
} as const;

export const isSpeed = (value: unknown): value is Speed => value === 0 || value === 1 || value === 2;

/** Exactly '0', '1' or '2'; anything else (spaces, newlines, JSON) is null. */
export const parseSpeed = (payload: string): Speed | null =>
  payload === '0' || payload === '1' || payload === '2' ? (Number(payload) as Speed) : null;
