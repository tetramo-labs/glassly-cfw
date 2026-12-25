#!/bin/bash
set -e
cd "$(dirname "$0")/../.."
OUT=${OUT:-/tmp/rayneo-raster-tests}
mkdir -p "$OUT"
clang -std=c11 -O1 -fsanitize=address,undefined -Wall -Wno-unused-function -Wno-unused-variable \
  -Ipatches -I"${GEN:-patches/generated}" -o "$OUT/raster_test" tools/host/raster_test.c
"$OUT/raster_test"
