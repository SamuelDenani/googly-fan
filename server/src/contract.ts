// Mirrors docs/mqtt-contract.md.
export type Speed = 0 | 1 | 2;

export const TOPIC = {
  set: 'home/fan/speed/set',
  state: 'home/fan/speed/state',
  armSet: 'home/fan/arm/set',
  armState: 'home/fan/arm/state',
  calibrationSet: 'home/fan/arm/calibration/set',
  calibrationState: 'home/fan/arm/calibration/state',
  availability: 'home/fan/availability',
} as const;

export const isSpeed = (value: unknown): value is Speed => value === 0 || value === 1 || value === 2;

/** Exactly '0', '1' or '2'; anything else (spaces, newlines, JSON) is null. */
export const parseSpeed = (payload: string): Speed | null =>
  payload === '0' || payload === '1' || payload === '2' ? (Number(payload) as Speed) : null;

/** Where the servo arm that engages the oscillation can be told to go. */
export type Position = 'up' | 'center' | 'down';

/** In degrees: the centre from the middle of the servo, each side from the centre. */
export interface Calibration {
  center: number;
  up: number;
  down: number;
  reverse: boolean;
  hold: boolean;
}

export const MAX_CENTER = 30;
export const MAX_TRAVEL = 60;

export const isPosition = (value: unknown): value is Position => value === 'up' || value === 'center' || value === 'down';

const whole = (value: unknown, low: number, high: number) =>
  Number.isInteger(value) && (value as number) >= low && (value as number) <= high;

export function isCalibration(value: unknown): value is Calibration {
  const c = value as Calibration | null;
  return (
    typeof c === 'object' &&
    c !== null &&
    whole(c.center, -MAX_CENTER, MAX_CENTER) &&
    whole(c.up, 0, MAX_TRAVEL) &&
    whole(c.down, 0, MAX_TRAVEL) &&
    typeof c.reverse === 'boolean' &&
    typeof c.hold === 'boolean'
  );
}

export const formatCalibration = ({ center, up, down, reverse, hold }: Calibration): string =>
  [center, up, down, Number(reverse), Number(hold)].join();

/** Null for anything that the board would not accept. */
export function parseCalibration(payload: string): Calibration | null {
  if (!/^-?\d{1,2}(,\d{1,2}){2}(,[01]){2}$/.test(payload)) return null;
  const [center, up, down, reverse, hold] = payload.split(',').map(Number) as [number, number, number, number, number];
  const calibration = { center, up, down, reverse: reverse === 1, hold: hold === 1 };
  return isCalibration(calibration) ? calibration : null;
}
