#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Build the RotoVerse firmware on GalaxiaSDK (sdk/, a submodule, MPL-2.0).
#   JIELI_TOOLCHAIN=~/.jieli/toolchain AC79_SDK=<AC79 SDK>/cpu/wl82/tools ./build.sh
# The SDK's build.sh compiles examples/<name>/ only, so this copies the SDK into build/tree, puts app/ there
# as examples/rotoverse, and builds it: build/rotoverse/rotoverse.bin, and the .fwsc in build/.
set -e
ROOT="$(cd "$(dirname "$0")" && pwd)"
TC="${JIELI_TOOLCHAIN:?JIELI_TOOLCHAIN must point at the JieLi Linux toolchain}"
AC79="${AC79_SDK:?AC79_SDK must point at the AC79 SDK's cpu/wl82/tools (uboot.boot, cfg_tool.bin)}"
[ -f "$ROOT/sdk/build.sh" ] || { echo "build.sh: sdk/ is empty: git submodule update --init --recursive"; exit 1; }

T="$ROOT/build/tree"
rm -rf "$T"; mkdir -p "$ROOT/build"
cp -R "$ROOT/sdk" "$T"
rm -rf "$T/build" "$T/.git"
mkdir -p "$T/examples/rotoverse"
cp "$ROOT/app/"*.c "$T/examples/rotoverse/"
# test variants: RV_DEFINE=RV_NO_LESLIE (or RV_NO_DRIVE, RV_NO_EQ) and RV_VARIANT=<name> for the output name
if [ -n "$RV_DEFINE" ]; then sed -i "1i #define $RV_DEFINE 1" "$T/examples/rotoverse/main.c"; fi
VAR="${RV_VARIANT:-}"
cp "$ROOT/app/"*.h "$T/examples/rotoverse/" 2>/dev/null || true

# The packer's constants: uboot.boot and cfg_tool.bin from the JieLi SDK (the SDK checks their hashes)
mkdir -p "$T/build/sdk"
cp "$AC79/uboot.boot" "$AC79/cfg_tool.bin" "$T/build/sdk/"

JIELI_TOOLCHAIN="$TC" sh "$T/build.sh" rotoverse

mkdir -p "$ROOT/build/rotoverse"
cp "$T/build/rotoverse/rotoverse.bin" "$ROOT/build/rotoverse/"
OUT="$ROOT/build/RotoVerse${VAR:+-$VAR}.fwsc"
python3 -I "$T/tools/gx_pkg.py" package "$T/build/rotoverse/rotoverse.bin" "$OUT"
ls -l "$OUT"
