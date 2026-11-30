#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
OUT=${OUT:-/tmp/rayneo-imu-tests}
mkdir -p "$OUT"
clang -std=c11 -O1 -fsanitize=address,undefined -Wall -Wno-unused-function \
  -Ipatches -Ipatches/generated -o "$OUT/imu_test" tools/host/imu_test.c -lm
"$OUT/imu_test"
