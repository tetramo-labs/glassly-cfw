#!/bin/sh
# Builds glassly.o for Halliday G2 build 2279. Offline; touches no device.
set -eu
cd "$(dirname "$0")"
if [ -z "${LLVM_BIN:-}" ]; then
  LLVM_BIN=$(ls -d "$HOME"/Library/Android/sdk/ndk/*/toolchains/llvm/prebuilt/*/bin 2>/dev/null | sort -V | tail -1)
fi
[ -x "$LLVM_BIN/clang" ] || { echo "no clang found; set LLVM_BIN to an LLVM bin directory" >&2; exit 1; }
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
core=../../nimo/runtime
flags="--target=arm-none-eabi -mcpu=cortex-m33 -mthumb -mfloat-abi=soft -Oz -mno-movt \
  -fno-builtin -ffreestanding -fno-stack-protector -fno-unwind-tables -fno-asynchronous-unwind-tables \
  -fno-vectorize -fno-slp-vectorize -mno-unaligned-access -Wall -Wextra -Werror -std=c11 \
  -mllvm -disable-ifcvt-simple -mllvm -disable-ifcvt-simple-false -mllvm -disable-ifcvt-triangle \
  -mllvm -disable-ifcvt-triangle-false -mllvm -disable-ifcvt-triangle-rev -mllvm -disable-ifcvt-diamond \
  -mllvm -disable-ifcvt-forked-diamond -mllvm -disable-early-ifcvt \
  -DMM_RASTER_COMMANDS -DMM_COMMAND_BUNDLES -DMM_RECT_COPY -I. -I$core/portable -I$core/nimo"
# The scene core is the NIMO runtime's copy, compiled as it stands; -ffile-prefix-map keeps this checkout's path out of the object.
objects=""
for source in glassly.c scene_port.c freestanding.c "$core/nimo/scene_session.c" "$core/portable/scene.c" "$core/portable/geometry.c" \
  "$core/portable/vector.c" "$core/portable/rle.c" "$core/portable/raster_commands.c" "$core/portable/rect_copy_commands.c"; do
  object="$t/$(basename "$source" .c).o"
  # shellcheck disable=SC2086
  "$LLVM_BIN/clang" $flags -Wno-unused-function -ffile-prefix-map="$(cd "$core" && pwd)"=nimo -c "$source" -o "$object"
  "$LLVM_BIN/llvm-objcopy" --remove-section=.ARM.exidx --remove-section=.rel.ARM.exidx "$object"
  objects="$objects $object"
done
# shellcheck disable=SC2086
"$LLVM_BIN/ld.lld" -r -T layout.ld $objects -o glassly.o
python3 -I resolve_calls.py glassly.o
undef=$("$LLVM_BIN/llvm-nm" -u glassly.o)
if [ -n "$undef" ]; then echo "undefined symbols:" >&2; echo "$undef" >&2; exit 1; fi
echo "undefined symbols: none"
"$LLVM_BIN/llvm-size" -A glassly.o
ls -l glassly.o
