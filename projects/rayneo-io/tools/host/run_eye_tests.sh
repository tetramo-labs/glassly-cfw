#!/bin/bash
set -e
cd "$(dirname "$0")/../.."
OUT=${OUT:-/tmp/rayneo-eye-tests}
mkdir -p "$OUT"
clang -std=c11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -Wno-int-to-pointer-cast \
  -Ipatches -I"${GEN:-patches/generated}" -o "$OUT/eye_test" tools/host/eye_test.c
"$OUT/eye_test"
