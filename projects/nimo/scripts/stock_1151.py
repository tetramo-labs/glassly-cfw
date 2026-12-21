"""Stock 1.1.5.1 build locations. See docs/runtime.md."""
VERSION = "1.1.5.1"
SHA256 = "baa41550d8af80b48a623c0b8bf006664804e83acee6520305bd9f4f341636bf"
GP = 0x02011B20
VERSION_OLD = "v1.1.5.1-20261027111705-8e6f7a-Debug"
# Code hooks replace exactly the witnessed 8 bytes. A jump hook is
# `auipc t1; jalr x0, t1` (the gate leaves on its own); a call hook is
# `auipc ra; jalr ra, ra` (the gate returns to address+8). `function` is the
# containing stock function, scanned so no branch lands inside the hook.
HOOKS = [
    {"name": "router-unrouted", "kind": "jump", "address": 0x0426E02E, "witness": "378637044a87d287",
     "target": "glassly_router_gate", "function": [0x0426DFA8, 384],
     "replay": ["lui\ta2,0x4378", "c.mv\ta4,s2", "c.mv\ta5,s4"]},
    {"name": "frame-flush", "kind": "call", "address": 0x041FD63C, "witness": "4a8781499c4b8297",
     "target": "glassly_flush_gate", "function": [0x041FD3E2, 1830],
     "replay": ["c.mv\ta4,s2", "c.li\ts3,0"]},
    {"name": "frame-kick", "kind": "jump", "address": 0x041F703C, "witness": "83c7514891cf0111",
     "target": "glassly_kick_gate", "function": [0x041F703C, 122],
     "replay": ["lbu\ta5,1157(gp)", "c.addi\tsp,-32"]},
    {"name": "ui-dispatch", "kind": "jump", "address": 0x04208DD2, "witness": "1971a2dca6daced6",
     "target": "glassly_input_gate", "function": [0x04208DD2, 7686], "listing": 40,
     "replay": ["c.addi16sp\tsp,-128", "c.swsp\ts0,120(sp)", "c.swsp\ts1,116(sp)", "c.swsp\ts3,108(sp)"]},
    {"name": "ancs-intake", "kind": "call", "address": 0x04274006, "witness": "ef8011041306a01c",
     "target": "glassly_ancs_intake_gate", "function": [0x04273E38, 532],
     "replay": ["addi\ta2,zero,458"]},
    {"name": "ancs-whitelist", "kind": "jump", "address": 0x042767D0, "witness": "411122c426c206c6",
     "target": "glassly_ancs_whitelist_gate", "function": [0x042767D0, 102],
     "replay": ["c.addi\tsp,-16", "c.swsp\ts0,8(sp)", "c.swsp\ts1,4(sp)", "c.swsp\tra,12(sp)"]},
    {"name": "head-event", "kind": "call", "address": 0x0422C7C8, "witness": "efe02cf0efb0c434",
     "target": "glassly_head_gate", "function": [0x0422C52C, 974], "replay": []},
    {"name": "imu-batch", "kind": "call", "address": 0x0422C5E0, "witness": "eff05fdc835544dd",
     "target": "glassly_imu_gate", "function": [0x0422C52C, 974], "replay": ["lhu\ta1,-556(s0)"]},
]
# The lease borrows one of the two stock framebuffers (runtime/nimo/stock.h).
# Every stock function that forms an address inside them, and what it does
# there; the build fails if the set changes. Only the commit (reached through
# the gated kick) writes the buffer the index bytes do not name.
FRAMEBUFFERS = (0x0202F064, 0x02053F04)
FB_INDEX = {"back": 0x020120FB, "front": 0x0201198A}
FB_USERS = [
    (0x041B4084, 0xFA3C, "startup copy source of the RAM code (never executed in place)"),
    (0x0200023A, 0x294, "LVGL flush: L8 to GRAY4 into the back buffer"),
    (0x041FCD42, 348, "commit helper: scroller band into a named buffer"),
    (0x041FD2C4, 286, "commit helper: back copied to front"),
    (0x041FD3E2, 1830, "frame task: clears margins of the buffer it flushes"),
    (0x041FDB08, 1826, "commit: copies back to front, flips the indices"),
    (0x041FE23E, 606, "scroller: draws into the back buffer"),
    (0x041FE51C, 470, "scroller: reads the back buffer"),
    (0x041FE6F2, 40, "returns the front buffer (screenshot, read only)"),
    (0x041FEBB2, 60, "clear: zeroes the back buffer"),
]
FB_INDEX_WRITERS = [(0x041FDB08, 1826)]   # the commit
FB_INDEX_READ_ONLY_TAKES = [0x041FD330]  # address of the front index in a register, loads only
# Byte replacements with witness bytes. The heap carve gives the runtime
# RAM_BLOCK and CRUMBS: the only heap region starts 4.25 KiB later and the boot
# .bss clear runs 4 KiB further, so the block is zeroed every boot, the
# breadcrumbs survive a reset, and no stock code allocates either.
STOCK_HEAP_START, HEAP_END = 0x0209BE74, 0x020FEFC0
RAM_BLOCK = (0x0209BE74, 0x0209CE74)
CRUMBS = (0x0209CE74, 0x0209CF74)
DATA_PATCHES = [
    {"name": "heap-region-start", "address": 0x04414F5C,
     "witness": "74be09024c31060002000000", "patched": "74cf09024c20060002000000"},
    {"name": "bss-clear-end", "address": 0x041C3B96, "witness": "b7c70902", "patched": "b7d70902"},
]
BSS_CLEAR_ADDI = 0x041C3B9A
RAM_CODE = (0x041B4084, 0x02000000, 0xFA3C)   # XIP source, RAM address, bytes (startup copy)
