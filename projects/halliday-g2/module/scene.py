"""Scene files for the Halliday G2 Glassly module (revision 3): messages of the retained scene protocol
(../../even-g2/patches/scene.c, shapes.h) in the frame file's envelope. Offline only."""
import struct

WAKE, HOLD, RELEASE = 6, 4, 1
PRESENT, TAG = 1, 4
LINE, RECT, RECT_FILL, CIRCLE, CIRCLE_FILL = 1, 2, 3, 4, 5
VISIBLE = 1


def scene_file(messages, sequence, wake=WAKE, flags=HOLD):
    """'GLS1', sequence u32, file length u32, wake mask, flags, message count, 0, then a u16 length before each message."""
    if not 0 <= len(messages) <= 255:
        raise ValueError("A scene file holds at most 255 messages.")
    body = b"".join(struct.pack("<H", len(m)) + m for m in messages)
    return b"GLS1" + struct.pack("<IIBBBB", sequence, 16 + len(body), wake, flags, len(messages), 0) + body


def reset(epoch, request):
    return struct.pack("<BHHB", 41, epoch, request, 0)


def record(kind, color, width, *params):
    """A 20-byte geometric record: type, flags (visible), gray 0..15, width, eight signed 16-bit parameters."""
    return struct.pack("<BBBB8h", kind, VISIBLE, color, width, *(list(params) + [0] * (8 - len(params))))


def show(epoch, request, objects, flags=PRESENT, background=0, ops=b""):
    """objects is [(id, version, record)]: each is defined and shown, in paint order."""
    puts = b"".join(struct.pack("<BII", 1, i, v) + r for i, v, r in objects)
    refs = b"".join(struct.pack("<II", i, v) for i, v, _ in objects)
    return struct.pack("<BHHBBB", 38, epoch, request, flags, background, len(objects)) + puts + struct.pack("<H", len(objects)) + refs + ops


def glide(object_id, dx, dy, frames, curve=(0, 0, 255, 255)):
    return struct.pack("<BIhhB4B", 4, object_id, dx, dy, frames, *curve)
