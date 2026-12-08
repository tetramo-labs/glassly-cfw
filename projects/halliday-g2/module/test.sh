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
PY
cc -Wall -Wextra -Werror -O1 -fsanitize=address,undefined test_decode.c -o "$t/test_decode"
"$t/test_decode" "$t/frame.glf" "$t/pixels.raw"
