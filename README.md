# RotoVerse

Firmware for the M-VAVE Galaxia: overdrive, Leslie (rotary speaker), reverb and equalizer, in that chain, with nine presets.
The effects are ported from [OrganVave](https://github.com/ruppert/organvave).

**Status:** stage 2 in progress. Done in the build: the controls, the bypass, the overdrive (K1, TUBE DRIVE; `tests/drive_host.c`),
the Leslie (slow, fast and stop from HOLD; `tests/rot_host.c`), the reverb (K4 send: OrganVave's ROOM in float, `app/rv_reverb.h`;
`tests/reverb_host.c`), the equalizer (K5 bass, K6 treble; `tests/eq_host.c`), the LEDs and the output level. The overdrive and the
equalizer run in float (`app/rv_dsp.h`, compared with OrganVave's integers in `tests/noise_host.c`): the integer versions made noise on
a pedal input. The nine presets (K2) are in RAM with placeholder values in `app/main.c` (`rv_factory`): each holds every setting, the knobs
included, and ON/OFF and the Leslie's state. A knob keeps a loaded value until it is moved past it (pickup). Still to do: saving the
presets in flash, the web editor. Not tested on hardware yet.

**Saving the presets:** the console command `presave` writes all nine presets to the flash (two 4 KiB sectors at 0xF4000 and 0xF5000,
A/B with a commit record, `app/rv_store.h`; `tests/store_host.c` cuts the power at every step of a save). The audio stalls for the
erase, about 40 ms, so the save is only on request. At power-up the saved bank is loaded; without one, the factory presets are used.
A change of preset keeps the edits of the preset being left in RAM until `presave`.

## Controls

| Control | Function |
| --- | --- |
| K1 (upper left) | overdrive gain (0 = bypass; 0.1 to 10.0) |
| K2 (selector, 9 positions) | preset |
| K3 (upper right) | master output |
| K4 (lower left) | reverb send |
| K5 (lower middle) | bass (equalizer, -12..+12 dB) |
| K6 (lower right) | treble (equalizer, -12..+12 dB) |
| ON/OFF (left footswitch) | bypass of the whole pedal |
| HOLD (right footswitch) | tap: slow / fast; hold 2 s: Leslie stop (the rotors halt in about 4 s from fast, 3 s from slow); a tap from stop goes to slow |

LEDs: red on = effects on. Green on = Leslie fast; off = slow; two quick blinks and a 1 s pause = stop.

## Build

Clone with submodules, then build with the JieLi toolchain and the AC79 SDK's `cpu/wl82/tools`:

    git clone --recurse-submodules https://github.com/ruppert/RotoVerse
    JIELI_TOOLCHAIN=<toolchain> AC79_SDK=<AC79 SDK>/cpu/wl82/tools ./build.sh

The result is `build/RotoVerse.fwsc`. `build.sh` copies `sdk/` into `build/tree`, adds `app/` there as the example
`rotoverse`, and builds it with the SDK's own scripts.

## License

GPL-3.0-only (see `LICENSE` and `CREDITS.md`). The GalaxiaSDK in `sdk/` is MPL-2.0.
