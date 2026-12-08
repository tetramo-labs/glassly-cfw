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
"$LLVM_BIN/clang" --target=arm-none-eabi -mcpu=cortex-m33 -mthumb -mfloat-abi=soft -Oz -mno-movt \
  -fno-builtin -ffreestanding -fno-stack-protector -fno-unwind-tables -fno-asynchronous-unwind-tables \
  -fno-vectorize -fno-slp-vectorize -Wall -Wextra -Werror \
  -mllvm -disable-ifcvt-simple -mllvm -disable-ifcvt-simple-false -mllvm -disable-ifcvt-triangle \
  -mllvm -disable-ifcvt-triangle-false -mllvm -disable-ifcvt-triangle-rev -mllvm -disable-ifcvt-diamond \
  -mllvm -disable-ifcvt-forked-diamond -mllvm -disable-early-ifcvt \
  -c glassly.c -o "$t/glassly.o"
"$LLVM_BIN/llvm-objcopy" --remove-section=.ARM.exidx --remove-section=.rel.ARM.exidx "$t/glassly.o"
"$LLVM_BIN/ld.lld" -r -T layout.ld "$t/glassly.o" -o glassly.o
undef=$("$LLVM_BIN/llvm-nm" -u glassly.o)
if [ -n "$undef" ]; then echo "undefined symbols:" >&2; echo "$undef" >&2; exit 1; fi
echo "undefined symbols: none"
"$LLVM_BIN/llvm-size" -A glassly.o
ls -l glassly.o
