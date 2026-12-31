import struct
import sys
import unittest
from pathlib import Path

PATCHES = Path(__file__).resolve().parents[1] / "projects/even-g2/patches"
sys.path.insert(0, str(PATCHES))

from audit_stock import references_into

BASE = 0x563000
NOP = 0xBF00
WINDOW = (0x563300, 0x563400)
RETIRED = (0x563200, 0x563800)


def image(at, *halves):
    code = [NOP] * 0x1000
    code[(at - BASE) // 2:(at - BASE) // 2 + len(halves)] = halves
    return struct.pack(f"<{len(code)}H", *code)


class ReferencesIntoTest(unittest.TestCase):
    def hits(self, at, *halves):
        return references_into(image(at, *halves), BASE, *WINDOW, RETIRED)

    def test_finds_every_kind_of_reference(self):
        for name, at, halves in (
            ("wide load", 0x563120, (0xF8DF, 0x0204)),
            ("wide load backwards", 0x563900, (0xF85F, 0x0604)),
            ("narrow load", 0x563100, (0x487F,)),
            ("branch with link", 0x563100, (0xF000, 0xF8FE)),
            ("branch with link backwards", 0x563900, (0xF7FF, 0xFCFE)),
            ("conditional branch", 0x563100, (0xF000, 0x80FE)),
            ("pointer", 0x564000, (0x3301, 0x0056)),
            ("pointer off a word boundary", 0x564002, (0x3301, 0x0056)),
        ):
            with self.subTest(name):
                self.assertEqual(self.hits(at, *halves), [at])

    def test_ignores_references_next_to_the_window(self):
        self.assertEqual(self.hits(0x563120, 0xF8DF, 0x01D8), [])
        self.assertEqual(self.hits(0x563120, 0xF8DF, 0x02DC), [])
        self.assertEqual(self.hits(0x564000, 0x3401, 0x0056), [])

    def test_ignores_retired_code(self):
        self.assertEqual(self.hits(0x563220, 0xF8DF, 0x0104), [])


if __name__ == "__main__":
    unittest.main()
