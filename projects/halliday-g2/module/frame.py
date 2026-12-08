"""Encoder for the GLF1 frame file read by the glassly module."""
import struct
import sys

W, H = 640, 480


def encode(pixels: bytes, sequence: int, wake: int = 0, flags: int = 0) -> bytes:
    if len(pixels) != W * H:
        raise ValueError(f"expected {W * H} pixels, got {len(pixels)}")
    rle = bytearray()
    i = 0
    while i < len(pixels):
        v = pixels[i]
        n = 1
        while i + n < len(pixels) and pixels[i + n] == v and n < 255:
            n += 1
        rle += bytes((n, v))
        i += n
    total = 16 + len(rle)
    return b"GLF1" + struct.pack("<IIBBH", sequence, total, wake, flags, 0) + bytes(rle)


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
