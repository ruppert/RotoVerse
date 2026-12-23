# RotoVerse

Firmware for the M-VAVE Galaxia: overdrive, Leslie (rotary speaker), reverb and equalizer, in that chain, with nine presets.
The effects are ported from [OrganVave](https://github.com/ruppert/organvave).

**Status:** stage 1 only. The controls, the bypass, the Leslie slow / fast / stop state, the LEDs and the output level work
in the build; the effects are not ported yet, so the audio passes through. Not tested on hardware yet.

## Controls

| Control | Function |
| --- | --- |
| K1 (upper left) | overdrive gain |
| K2 (selector, 9 positions) | preset |
| K3 (upper right) | master output |
| K4 (lower left) | reverb send |
| K5 (lower middle) | bass |
| K6 (lower right) | treble |
| ON/OFF (left footswitch) | bypass of the whole pedal |
| HOLD (right footswitch) | tap: slow / fast; hold 2 s: Leslie stop; a tap from stop goes to slow |

LEDs: red on = effects on. Green on = Leslie fast; off = slow; two quick blinks and a 1 s pause = stop.

## Build

Clone with submodules, then build with the JieLi toolchain and the AC79 SDK's `cpu/wl82/tools`:

    git clone --recurse-submodules https://github.com/ruppert/RotoVerse
    JIELI_TOOLCHAIN=<toolchain> AC79_SDK=<AC79 SDK>/cpu/wl82/tools ./build.sh

The result is `build/RotoVerse.fwsc`. `build.sh` copies `sdk/` into `build/tree`, adds `app/` there as the example
`rotoverse`, and builds it with the SDK's own scripts.

## License

GPL-3.0-only (see `LICENSE` and `CREDITS.md`). The GalaxiaSDK in `sdk/` is MPL-2.0.
