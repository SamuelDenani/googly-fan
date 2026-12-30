// Compiles the fan's logic (lib/fan) into fan.wasm, which stays in the repository so that running the
// simulated board needs no compiler. Needs Zig, in the version that scripts/firmware.mjs of
// vendor/electrowright names. CI builds it again and refuses an old one.
import { buildDevice } from '../../vendor/electrowright/scripts/firmware.mjs';

const { wasm } = await buildDevice(`${import.meta.dirname}/fan`, import.meta.dirname, { host: false });
console.log(wasm);
