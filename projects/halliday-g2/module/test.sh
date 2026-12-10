#!/bin/sh
set -eu
cd "$(dirname "$0")"
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
python3 -I - "$t" <<'PY'
import sys
sys.path.insert(0, ".")
import frame
import scene
px = frame.test_pixels()
open(sys.argv[1] + "/pixels.raw", "wb").write(px)
open(sys.argv[1] + "/frame.glf", "wb").write(frame.encode(px, 7, wake=2))
rect = bytes(0x40 if i % 3 else 0xF0 for i in range(37 * 21))
open(sys.argv[1] + "/rect.glf", "wb").write(frame.encode_rect(rect, 8, 7, 100, 50, 37, 21))
epoch = 0x4E35
white = (1, 1, scene.record(scene.RECT_FILL, 15, 0, 100, 50, 40, 20))
gray = (2, 1, scene.record(scene.RECT_FILL, 5, 0, 120, 60, 40, 20))
open(sys.argv[1] + "/scene.gls", "wb").write(scene.scene_file([scene.reset(epoch, 1), scene.show(epoch, 2, [white, gray])], 21))
move = scene.show(epoch, 3, [white, gray], flags=scene.PRESENT | scene.TAG, ops=scene.glide(1, 200, 0, 10))
open(sys.argv[1] + "/move.gls", "wb").write(scene.scene_file([move], 22))
open(sys.argv[1] + "/stale.gls", "wb").write(scene.scene_file([scene.show(epoch + 1, 4, [white]), scene.reset(epoch + 1, 5)], 23))
PY
cc -Wall -Wextra -Werror -O1 -fsanitize=address,undefined test_decode.c -o "$t/test_decode"
"$t/test_decode" "$t/frame.glf" "$t/pixels.raw" "$t/rect.glf"
core=../../nimo/runtime
cc -Wall -Wextra -Werror -Wno-unused-function -O1 -fsanitize=address,undefined -std=c11 \
  -DMM_RASTER_COMMANDS -DMM_COMMAND_BUNDLES -DMM_RECT_COPY -I. -I"$core/portable" -I"$core/nimo" \
  test_scene.c scene_port.c "$core/nimo/scene_session.c" "$core/portable/scene.c" "$core/portable/geometry.c" \
  "$core/portable/vector.c" "$core/portable/rle.c" "$core/portable/raster_commands.c" "$core/portable/rect_copy_commands.c" \
  -o "$t/test_scene"
"$t/test_scene" "$t/scene.gls" "$t/move.gls" "$t/stale.gls" "$t/frame.glf"
