"""Encoder for the GLF1 frame file read by the glassly module."""
import struct
import sys

W, H = 640, 480


RECT = 16


def _runs(pixels: bytes) -> bytes:
    rle = bytearray()
    i = 0
    while i < len(pixels):
        v = pixels[i]
        n = 1
        while i + n < len(pixels) and pixels[i + n] == v and n < 255:
            n += 1
        rle += bytes((n, v))
        i += n
    return bytes(rle)


def encode(pixels: bytes, sequence: int, wake: int = 0, flags: int = 0) -> bytes:
    if len(pixels) != W * H:
        raise ValueError(f"expected {W * H} pixels, got {len(pixels)}")
    rle = _runs(pixels)
    return b"GLF1" + struct.pack("<IIBBH", sequence, 16 + len(rle), wake, flags, 0) + rle


def encode_rect(pixels: bytes, sequence: int, base: int, x: int, y: int, w: int, h: int,
                wake: int = 0, flags: int = 4) -> bytes:
    """The w by h pixels at x, y of a frame that otherwise equals the held frame whose sequence is base."""
    if w < 1 or h < 1 or x < 0 or y < 0 or x + w > W or y + h > H:
        raise ValueError(f"rectangle {x},{y} {w}x{h} leaves the {W}x{H} frame")
    if len(pixels) != w * h:
        raise ValueError(f"expected {w * h} pixels, got {len(pixels)}")
    rle = _runs(pixels)
    return (b"GLF1" + struct.pack("<IIBBH", sequence, 28 + len(rle), wake, flags | RECT, 0)
            + struct.pack("<IHHHH", base, x, y, w, h) + rle)


def keep(sequence: int) -> bytes:
    """A frame with no pixels that only extends the hold of the one on screen."""
    return b"GLF1" + struct.pack("<IIBBH", sequence, 16, 0, 8, 0)


def test_pixels() -> bytes:
    px = bytearray(W * H)
    for y in range(H):
        for x in range(W):
            if x < 4 or y < 4 or x >= W - 4 or y >= H - 4 or abs(x * H // W - y) < 3:
                px[y * W + x] = 255 if (x + y) % 7 else 90
    return bytes(px)


if __name__ == "__main__":
    with open(sys.argv[1], "wb") as f:
        f.write(encode(test_pixels(), 1))
