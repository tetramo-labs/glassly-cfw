#!/bin/sh
set -eu
cd "$(dirname "$0")"
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
python3 -I - "$t" <<'PY'
import sys
sys.path.insert(0, ".")
import frame
px = frame.test_pixels()
open(sys.argv[1] + "/pixels.raw", "wb").write(px)
open(sys.argv[1] + "/frame.glf", "wb").write(frame.encode(px, 7, wake=2))
rect = bytes(0x40 if i % 3 else 0xF0 for i in range(37 * 21))
open(sys.argv[1] + "/rect.glf", "wb").write(frame.encode_rect(rect, 8, 7, 100, 50, 37, 21))
PY
cc -Wall -Wextra -Werror -O1 -fsanitize=address,undefined test_decode.c -o "$t/test_decode"
"$t/test_decode" "$t/frame.glf" "$t/pixels.raw" "$t/rect.glf"
