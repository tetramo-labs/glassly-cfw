"""Pinned 1.1.6.4 Release locations and lossless glyph-table packing."""
import struct

from nimo_ota import require, sha

VERSION = "1.1.6.4"
SHA256 = "9df4ebc137f162f36e27ede994bf9087eb3582e3c00003d50a06a7805c6da0e0"
VERSION_OLD = "v1.1.6.4-20261211221840-db4148-Release"
GP = 0x02012128
RAM_CODE = (0x041B4084, 0x02000000, 0xFA90)
STOCK_HEAP_START, HEAP_END = 0x020AC6C4, 0x020FEFC0
RAM_BLOCK = (STOCK_HEAP_START, 0x020AD6C4)
CRUMBS = (RAM_BLOCK[1], 0x020AD7C4)
DATA_PATCHES = [
    {"name": "heap-region-start", "address": 0x04466BF8,
     "witness": "c4c60a02fc28050002000000", "patched": "c4d70a02fc17050002000000"},
    {"name": "bss-clear-end", "address": 0x041C3BEA, "witness": "b7c70a02", "patched": "b7d70a02"},
]
BSS_CLEAR_ADDI = 0x041C3BEE

HOOKS = [
    {"name": "router-unrouted", "kind": "jump", "address": 0x0428C5AC, "witness": "37c63b04b7c53b04",
     "target": "glassly_router_gate", "function": [0x0428C3DC, 0x2D2],
     "replay": ["lui\ta2,0x43bc", "lui\ta1,0x43bc"]},
    {"name": "frame-flush", "kind": "call", "address": 0x0420DE44, "witness": "2687d2869c4b8297",
     "target": "glassly_flush_gate", "function": [0x0420DAD4, 0xA0C],
     "replay": ["c.mv\ta4,s1", "c.mv\ta3,s4"]},
    {"name": "frame-kick", "kind": "jump", "address": 0x042059D8, "witness": "83c7117691cf0111",
     "target": "glassly_kick_gate", "function": [0x042059D8, 122],
     "replay": ["lbu\ta5,1889(gp)", "c.addi\tsp,-32"]},
    {"name": "ui-dispatch", "kind": "jump", "address": 0x0421C37C, "witness": "2571232c8118232a9118",
     "target": "glassly_input_gate", "function": [0x0421C37C, 0x2400], "listing": 40,
     "replay": ["c.addi16sp\tsp,-416", "sw\ts0,408(sp)", "sw\ts1,404(sp)"]},
    {"name": "ancs-intake", "kind": "call", "address": 0x0429C334, "witness": "ef4093041306a01c",
     "target": "glassly_ancs_intake_gate", "function": [0x0429C166, 534], "replay": ["addi\ta2,zero,458"]},
    {"name": "ancs-whitelist", "kind": "jump", "address": 0x0429EAF2, "witness": "411122c426c206c6",
     "target": "glassly_ancs_whitelist_gate", "function": [0x0429EAF2, 102],
     "replay": ["c.addi\tsp,-16", "c.swsp\ts0,8(sp)", "c.swsp\ts1,4(sp)", "c.swsp\tra,12(sp)"]},
    {"name": "head-event", "kind": "call", "address": 0x0424B75C, "witness": "efe0db9cef409539",
     "target": "glassly_head_gate", "function": [0x0424B45C, 0x450], "replay": []},
    {"name": "imu-batch", "kind": "call", "address": 0x0424B51C, "witness": "eff09fcf8355c4dc",
     "target": "glassly_imu_gate", "function": [0x0424B45C, 0x450], "replay": ["lhu\ta1,-564(s0)"]},
    {"name": "head-up-display-setting", "kind": "call", "address": 0x042A0CBE, "witness": "ef30d5da83477502",
     "target": "glassly_head_up_gate", "function": [0x042A0C54, 0x182], "replay": ["lbu\ta5,39(a0)"], "since": 19},
]

FRAMEBUFFERS = (0x020358C4, 0x0205A764)
FB_INDEX = {"back": 0x02012A77, "front": 0x020120A6}
FB_USERS = [
    (RAM_CODE[0], RAM_CODE[2], "startup copy source"),
    (0x0200023A, 0x300, "LVGL flush into back"),
    (0x0420D2D6, 0x180, "commit scroller band"),
    (0x0420D98E, 0x146, "commit back to front helper"),
    (0x0420DAD4, 0xA0C, "frame task"),
    (0x0420E4E0, 0x904, "commit and flip"),
    (0x0420EDE4, 0x3BA, "scroller draw"),
    (0x0420F19E, 0x1DE, "scroller read"),
    (0x0420F37C, 40, "return front"),
    (0x0420F3A4, 0xCC, "front screenshot callback"),
    (0x0420FA6A, 0x3E, "clear back"),
]
FB_INDEX_WRITERS = [(0x0420E4E0, 0x904)]
FB_INDEX_READ_ONLY_TAKES = [0x0420DA10]

RECORDS, RUNTIME, FONT = 0x0443EA88, 0x04445C80, 0x04455310
COUNT = (FONT - RECORDS) // 8


def pack_records(raw):
    """Eight records share a bitmap base. Each gets a byte delta and a metric index."""
    metrics = {}
    blocks = bytearray()
    for start in range(0, len(raw), 64):
        group = bytearray(20)
        base = struct.unpack_from("<I", raw, start)[0] & 0xfffff
        struct.pack_into("<I", group, 0, base)
        for i, (word, box) in enumerate(struct.iter_unpack("<II", raw[start:start + 64])):
            delta = (word & 0xfffff) - base
            require(0 <= delta <= 255, "glyph bitmap delta outside block")
            key = (word & 0xfff00000, box)
            group[4 + i * 2] = delta
            group[5 + i * 2] = metrics.setdefault(key, len(metrics))
        blocks.extend(group)
    require(len(metrics) == 39, "unexpected glyph metrics")
    packed = b"".join(struct.pack("<II", *key) for key in metrics) + blocks
    for gid, (word, box) in enumerate(struct.iter_unpack("<II", raw)):
        pos = len(metrics) * 8 + (gid // 8) * 20
        base = struct.unpack_from("<I", packed, pos)[0]
        delta, index = struct.unpack_from("BB", packed, pos + 4 + (gid % 8) * 2)
        advance, shape = struct.unpack_from("<II", packed, index * 8)
        require((advance + base + delta, shape) == (word, box), f"glyph {gid} failed round trip")
    return packed


def install(body, load, blob, symbols):
    start, origin, end = RECORDS - load, RUNTIME - load, FONT - load
    require(struct.unpack_from("<II", body, end) == (0x042651AA, 0x04264EDE), "font callbacks changed")
    require(struct.unpack_from("<II", body, 0x043F9F28 - load) == (0x043F9F40, RECORDS), "font tables changed")
    require(body.count(struct.pack("<I", RECORDS)) == 1, "unexpected reference to glyph records")
    require(all(body[i] != 0x7e for i in range(0x043BC198 - load, 0x043BC198 - load + 77 * 8, 8)),
            "stock router claims Glassly command")
    packed = pack_records(body[start:end])
    require(start + len(packed) <= origin and origin + len(blob) <= end, "runtime overlaps font")
    body[start:end] = packed.ljust(origin - start, b"\0") + blob.ljust(end - origin, b"\0")
    struct.pack_into("<II", body, end, symbols["compact_metrics"], symbols["compact_bitmap"])
    return {"glyphs": COUNT, "packed_bytes": len(packed), "packed_sha256": sha(packed),
            "original_bytes": end - start, "roundtrip": True}
