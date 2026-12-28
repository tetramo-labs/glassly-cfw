#!/bin/bash
set -e
cd "$(dirname "$0")/../.."
OUT=${OUT:-/tmp/rayneo-crown-tests}
mkdir -p "$OUT"
clang -std=c11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-function -Wno-unused-parameter \
  -Ipatches -I"${GEN:-patches/generated}" -o "$OUT/crown_test" tools/host/crown_test.c
"$OUT/crown_test"
