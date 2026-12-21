#!/usr/bin/env python3
"""Build a GLASSLYCFW runtime image for NIMO stock 1.1.5.1 or 1.1.6.4.

Applies a string-edit manifest (patches/glasslycfw-*/<base>.json) with the
version tag set to GLASSLYCFW/<revision>, compiles runtime/nimo/ and the
portable scene core for a checked XIP range in the application,
applies each witnessed data patch and code hook, places the blob, repacks the
OTA, and checks the result: every patched site is disassembled and decoded,
no stock branch lands inside a hook, and no other byte changed. Offline only.
"""
import argparse
import functools
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_cfw  # noqa: E402
import nimo_ota  # noqa: E402
import runtime_scan  # noqa: E402
import stock_1151  # noqa: E402
import stock_1164  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
TOOLS = ROOT / ".tools/riscv-toolchain/xpack-riscv-none-elf-gcc-15.2.0-1/bin"
if not TOOLS.is_dir():
    TOOLS = ROOT.parent / "memomind-one" / TOOLS.relative_to(ROOT)
RUNTIME = ROOT / "runtime/nimo"
PORTABLE = ROOT / "runtime/portable"
SOURCES = [RUNTIME / n for n in ("entry.S", "glassly.c", "display.c", "scene_session.c", "text.c", "ancs.c", "light.c", "freestanding.c")] + \
          [PORTABLE / n for n in ("scene.c", "geometry.c", "vector.c", "rle.c", "raster_commands.c",
                                  "rect_copy_commands.c")]
APP_TYPE = 0x20
LOAD = 0x041B4020
# The maximum store is 64 KiB. 1.1.6.4 can select a smaller one at acquire.
DEFINES = ["-DMM_SCENE_STEREO_EYES", "-DMM_SCENE_FIXED_EYE", "-DMM_RASTER_COMMANDS",
           "-DMM_COMMAND_BUNDLES", "-DMM_RECT_COPY", "-DCFW_CACHE_OBJECTS=128u", "-DCFW_CACHE_ASSETS=128u",
           "-DCFW_TEXTURE_CACHE_SIZE=65536u"]
# RV32IMC: the core has no A extension (no AMO/LR/SC anywhere in the stock
# code; it masks interrupts instead), and wide accesses stay aligned.
FLAGS = ["-march=rv32imc", "-mabi=ilp32", "-mstrict-align", "-mcmodel=medany", "-mno-relax", "-msmall-data-limit=0",
         "-Os", "-ffreestanding", "-fno-builtin", "-fno-common", "-fno-pic", "-fno-pie", "-fno-stack-protector",
         "-fno-tree-loop-distribute-patterns", "-fno-jump-tables", "-ffunction-sections", "-fdata-sections",
         "-fstack-usage", "-Wall", "-Wextra", "-Werror", "-nostdlib", "-std=c11"]
MAX_FRAME = 512
# mm_scene_memcpy copies words only when both pointers are 4-aligned (tested
# at run time); every other packet read is bytewise.
PACKET_WIDE_REVIEWED = ("mm_scene_memcpy",)
# The GUI task (gui_task, created at 0x04207004 from the attributes at
# 0x0430d148) has a 32 KiB stack; its loop and async drain take 576 B above a
# posted job and send_response's static chain about 1.4 KiB.
UI_TASK_STACK = 32768
UI_STACK_BUDGET = 8192
# The router task already runs build_response with a 608-byte frame; the
# command handler's 500-byte reply buffer lives there too (as in revision 4).
FRAME_ALLOWANCE = {"glassly_command": 640}


def tool(name):
    return str(TOOLS / f"riscv-none-elf-{name}")


def run(*args):
    return subprocess.run([str(a) for a in args], check=True, capture_output=True, text=True).stdout


def linker_script(origin, limit):
    return f"""
MEMORY {{ rx (rx) : ORIGIN = {origin:#x}, LENGTH = {limit:#x} }}
SECTIONS {{
  .text : {{
    KEEP(*(.text.entry))
    *(.text .text.*)
    *(.rodata .rodata.* .srodata .srodata.*)
  }} > rx
  .data : {{ *(.data .data.* .sdata .sdata.*) }} > rx
  .bss : {{ *(.bss .bss.* .sbss .sbss.* COMMON) }} > rx
  /DISCARD/ : {{ *(.comment) *(.note*) *(.riscv.attributes) *(.eh_frame*) }}
}}
ASSERT(SIZEOF(.data) == 0, "the runtime runs from flash: no writable statics")
ASSERT(SIZEOF(.bss) == 0, "the runtime runs from flash: no writable statics")
"""


def size_breakdown(map_text):
    """Bytes each object contributes to the linked .text (after gc-sections)."""
    sizes = {}
    output = False
    pending = None
    for line in map_text.splitlines():
        if line.startswith(".text"):
            output = True
            continue
        if output and line and not line.startswith(" "):
            output = line.startswith(".text")
            continue
        if not output:
            continue
        m = re.match(r"^ (\.\S+)?\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S+\.o)$", line)
        if m and (m.group(1) or pending):
            sizes[Path(m.group(4)).stem] = sizes.get(Path(m.group(4)).stem, 0) + int(m.group(3), 16)
            pending = None
            continue
        pending = re.match(r"^ \.\S+$", line)
    return dict(sorted(sizes.items(), key=lambda kv: -kv[1]))


def compile_runtime(origin, limit, revision, out, profile):
    out.mkdir(parents=True, exist_ok=True)
    script = out / "runtime.ld"
    script.write_text(linker_script(origin, limit))
    include = ["-I" + str(RUNTIME), "-I" + str(PORTABLE)]
    objects = []
    sources = SOURCES
    if profile is stock_1164:
        include += ["-DNIMO_1164", "-DMM_SMALL_STORE_FALLBACK"]
        sources = [*sources, RUNTIME / "compact_font.c"]
    for source in sources:
        obj = out / (source.stem + ".o")
        extra = ["-Wno-unused-function"] if source.parent == PORTABLE else ["-Wcast-align=strict"]
        run(tool("gcc"), *FLAGS, *extra, *DEFINES, *include, f"-DGLASSLY_CFW_REVISION={revision}",
            "-c", source, "-o", obj)
        objects.append(obj)
    profile_link = (["-Wl,--undefined=compact_metrics,--undefined=compact_bitmap"]
                    if profile is stock_1164 else [])
    elf = out / "runtime.elf"
    run(tool("gcc"), *FLAGS, "-T", script, "-Wl,--gc-sections,--no-relax,--build-id=none,--fatal-warnings",
        f"-Wl,-Map={out / 'runtime.map'}", *profile_link, *objects, "-o", elf)
    undefined = run(tool("nm"), "-u", elf).split()
    nimo_ota.require(not undefined, f"undefined symbols: {undefined}")
    blob_path = out / "runtime.bin"
    run(tool("objcopy"), "-O", "binary", "--only-section=.text", elf, blob_path)
    asm = run(tool("objdump"), "-d", "-M", "no-aliases", elf)
    (out / "runtime.asm").write_text(asm)
    readelf = run(tool("readelf"), "-sW", elf)
    (out / "symbols.txt").write_text(readelf)
    symbols = {}
    for line in run(tool("nm"), elf).splitlines():
        value, kind, name = line.split()
        if kind in "Tt":
            symbols[name] = int(value, 16)
    frames = []
    for su in sorted(out.glob("*.su")):
        for row in su.read_text().splitlines():
            where, size, kind = row.split("\t")
            frames.append({"function": where, "bytes": int(size), "kind": kind})
    bad = [f for f in frames if f["kind"] != "static" or
           f["bytes"] > FRAME_ALLOWANCE.get(f["function"].rsplit(":", 1)[-1], MAX_FRAME)]
    nimo_ota.require(not bad, f"stack frames over {MAX_FRAME} bytes or dynamic: {bad}")
    largest = sorted(frames, key=lambda f: -f["bytes"])[:5]
    breakdown = size_breakdown((out / "runtime.map").read_text())
    scan = runtime_scan.scan(asm, readelf)
    nimo_ota.require(not scan["isa"], f"instructions outside RV32IMC: {scan['isa'][:8]}")
    packet = [a for a in scan["packet_wide_accesses"] if not a["function"].startswith(PACKET_WIDE_REVIEWED)]
    nimo_ota.require(not packet, f"multi-byte accesses through packet pointers: {packet}")
    nimo_ota.require(scan["ui_max"] <= UI_STACK_BUDGET, f"UI-task frame chain {scan['ui_max']} B over {UI_STACK_BUDGET}")
    return blob_path.read_bytes(), symbols, asm, breakdown, largest, scan


def auipc_pair(at, target, rd, rs_jalr, rd_jalr):
    offset = target - at
    hi = (offset + 0x800) >> 12
    lo = offset - (hi << 12)
    auipc = ((hi & 0xFFFFF) << 12) | (rd << 7) | 0x17
    jalr = ((lo & 0xFFF) << 20) | (rs_jalr << 15) | (rd_jalr << 7) | 0x67
    return struct.pack("<II", auipc, jalr)


def hook_bytes(hook, target):
    if hook["kind"] == "jump":
        return auipc_pair(hook["address"], target, 6, 6, 0)      # auipc t1; jalr x0, lo(t1)
    return auipc_pair(hook["address"], target, 1, 1, 1)          # auipc ra; jalr ra, lo(ra)


def disassemble(data, address):
    return list(_disassemble(bytes(data), address))


@functools.lru_cache(maxsize=8)
def _disassemble(data, address):
    with tempfile.NamedTemporaryFile(suffix=".bin") as f:
        f.write(data)
        f.flush()
        text = run(tool("objdump"), "-D", "-b", "binary", "-m", "riscv:rv32", "-M", "no-aliases",
                   f"--adjust-vma={address:#x}", f.name)
    rows = []
    for line in text.splitlines():
        m = re.match(r"^\s*([0-9a-f]+):\s+([0-9a-f]+)\s+(\S+)\s*(.*)$", line)
        if m:
            rows.append((int(m.group(1), 16), m.group(3), m.group(4).split("#")[0].strip()))
    return tuple(rows)


def decode_auipc_pair(rows):
    (a0, m0, o0), (a1, m1, o1) = rows[0], rows[1]
    nimo_ota.require(m0 == "auipc" and m1 == "jalr", f"not an auipc/jalr pair: {rows[:2]}")
    rd, hi = o0.split(",")
    m = re.match(r"(\w+),(-?\d+)\((\w+)\)", o1)
    nimo_ota.require(m is not None, f"unexpected jalr operands {o1}")
    hi = int(hi, 0)
    target = (a0 + (hi << 12) + int(m.group(2))) & 0xFFFFFFFF
    return rd, m.group(1), m.group(3), target


def branch_targets(rows):
    targets = []
    for address, mnemonic, operands in rows:
        if mnemonic.startswith(("b", "c.b", "jal", "c.j")) and not mnemonic.startswith(("jalr", "c.jr", "c.jalr")):
            last = operands.split(",")[-1]
            if re.fullmatch(r"0x[0-9a-f]+", last):
                targets.append((address, int(last, 16)))
    return targets


def gate_listing(asm, symbol, count):
    lines = asm.split(f"<{symbol}>:\n", 1)[1].splitlines()
    rows = []
    for line in lines:
        m = re.match(r"^\s*([0-9a-f]+):\s+[0-9a-f]+\s+(\S+)\s*(.*)$", line)
        if not m:
            break
        rows.append(f"{m.group(2)}\t{m.group(3).split('#')[0].strip()}".rstrip())
        if len(rows) == count:
            break
    return rows


def ram_header_constants(profile):
    text = run(tool("gcc"), "-E", "-dM", "-D__ASSEMBLER__",
               *(["-DNIMO_1164"] if profile is stock_1164 else []), RUNTIME / "ram.h")
    values = [int(re.search(rf"#define {name} (0x[0-9a-f]+)", text).group(1), 16)
              for name in ("NIMO_RAM_BASE", "NIMO_RAM_BYTES", "NIMO_CRUMB_BASE", "NIMO_CRUMB_BYTES")]
    return tuple(values)


NO_DEST = {"sb", "sh", "sw", "c.sw", "c.swsp", "fsw", "c.fsw", "c.fswsp", "c.fsd", "c.fsdsp",
           "beq", "bne", "blt", "bge", "bltu", "bgeu", "c.beqz", "c.bnez", "c.j", "c.jr"}


def stock_references(profile, body, lo, hi):
    """Stock instructions that compute an address in [lo, hi) (lui/auipc plus
    addi or a load/store offset), XIP code and the startup RAM-code copy."""
    hits = []
    xip, ram, size = profile.RAM_CODE
    for data, vma in ((bytes(body), LOAD), (bytes(body[xip - LOAD:xip - LOAD + size]), ram)):
        upper = {}
        for address, mnemonic, operands in disassemble(data, vma):
            ops = [o.strip() for o in operands.split(",")] if operands else []
            if mnemonic == "lui" and len(ops) == 2:
                upper[ops[0]] = int(ops[1], 0) << 12
                continue
            if mnemonic == "auipc" and len(ops) == 2:
                upper[ops[0]] = (address + (int(ops[1], 0) << 12)) & 0xFFFFFFFF
                continue
            base = imm = None
            if mnemonic == "addi" and len(ops) == 3 and ops[1] in upper:
                base, imm = ops[1], int(ops[2], 0)
            m = re.match(r"(-?\d+)\((\w+)\)", ops[-1]) if ops else None
            if m and m.group(2) in upper:
                base, imm = m.group(2), int(m.group(1))
            if base is not None and lo <= (upper[base] + imm) & 0xFFFFFFFF < hi:
                hits.append((address, mnemonic, operands, (upper[base] + imm) & 0xFFFFFFFF))
            if ops and mnemonic not in NO_DEST:
                upper.pop(ops[0], None)
    return hits


def gp_references(profile, body, targets):
    """Stock instructions that reach one of `targets` through gp: a load or
    store with a gp base, or `addi rd, gp, imm` taking the address."""
    hits = []
    xip, ram, size = profile.RAM_CODE
    for data, vma in ((bytes(body), LOAD), (bytes(body[xip - LOAD:xip - LOAD + size]), ram)):
        for address, mnemonic, operands in disassemble(data, vma):
            ops = [o.strip() for o in operands.split(",")] if operands else []
            value = None
            if mnemonic in ("addi", "c.addi") and len(ops) == 3 and ops[1] == "gp":
                value = profile.GP + int(ops[2], 0)
            m = re.match(r"(-?\d+)\(gp\)", ops[-1]) if ops else None
            if m:
                value = profile.GP + int(m.group(1))
            if value in targets:
                hits.append((address, mnemonic, operands, value))
    return hits


def in_ranges(address, ranges):
    return any(start <= address < start + size for start, size in ranges)


def check_framebuffers(profile, body):
    users = {}
    for address, mnemonic, operands, value in stock_references(profile, body, *profile.FRAMEBUFFERS):
        owner = next((u for u in profile.FB_USERS if u[0] <= address < u[0] + u[1]), None)
        nimo_ota.require(owner is not None, f"unlisted stock framebuffer user at {address:#x}: {mnemonic} {operands}")
        users.setdefault(owner[2], []).append(f"{address:#010x} {mnemonic} {operands} -> {value:#x}")
    nimo_ota.require(len(users) == len(profile.FB_USERS), f"listed framebuffer users no longer reach them: {sorted(users)}")
    index = gp_references(profile, body, set(profile.FB_INDEX.values()))
    for name, address in profile.FB_INDEX.items():
        absolute = stock_references(profile, body, address, address + 1)
        if profile is stock_1151 or name == "front":
            nimo_ota.require(not absolute, f"{name} index formed without gp")
        index.extend(absolute)
        nimo_ota.require(any(v == address for _, _, _, v in index), f"no references to {name} index")
    for address, mnemonic, operands, value in index:
        load = mnemonic in ("lbu", "lb", "c.lbu")
        nimo_ota.require(load or in_ranges(address, profile.FB_INDEX_WRITERS) or address in profile.FB_INDEX_READ_ONLY_TAKES,
                         f"stock code outside the commit writes or takes a framebuffer index: "
                         f"{address:#x} {mnemonic} {operands}")
    return {"users": users, "index_references": [f"{a:#010x} {m} {o} -> {v:#x}" for a, m, o, v in index]}


def check_data_patches(profile, body):
    start, size, caps = struct.unpack_from("<III", body, profile.DATA_PATCHES[0]["address"] - LOAD)
    nimo_ota.require((start, caps) == (profile.CRUMBS[1], 2) and start + size == profile.HEAP_END,
                     "heap region does not start past the breadcrumbs and keep its end")
    clear = profile.BSS_CLEAR_ADDI - 4
    rows = disassemble(bytes(body[clear - LOAD:clear - LOAD + 8]), clear)
    nimo_ota.require([r[1] for r in rows[:2]] == ["lui", "addi"], "bss clear end is not lui/addi")
    hi = int(rows[0][2].split(",")[1], 0)
    lo = int(rows[1][2].split(",")[2], 0)
    nimo_ota.require(((hi << 12) + lo) & 0xFFFFFFFF == profile.RAM_BLOCK[1], "bss clear does not end at the RAM block end")
    base, ram_bytes, crumb_base, crumb_bytes = ram_header_constants(profile)
    nimo_ota.require((base, base + ram_bytes) == profile.RAM_BLOCK and (crumb_base, crumb_base + crumb_bytes) == profile.CRUMBS,
                     "runtime/nimo/ram.h disagrees with the carve")
    # No stock instruction addresses the carve except the clear's end bound.
    refs = stock_references(profile, body, profile.STOCK_HEAP_START - 16, profile.CRUMBS[1] + 16)
    nimo_ota.require([(a, v) for a, _, _, v in refs] == [(profile.BSS_CLEAR_ADDI, profile.RAM_BLOCK[1])],
                     f"stock code addresses the runtime RAM: {[(hex(a), m, o, hex(v)) for a, m, o, v in refs]}")
    return {"heap_region": [hex(start), hex(size), caps], "crumbs": [hex(profile.CRUMBS[0]), hex(profile.CRUMBS[1])],
            "stock_references": [f"{a:#010x} {m} {o} -> {v:#x}" for a, m, o, v in refs],
            "bss_clear_end": hex(((hi << 12) + lo) & 0xFFFFFFFF),
            "bss_clear_listing": [f"{a:#010x} {m} {o}" for a, m, o in rows[:2]]}


def label_cfw(image, profile=stock_1151):
    # Use the GET_VERSION encoding for the OTA label. The installed base stays at 1.x.
    word = (2 << 28) | (1 << 21) | ((6 << 12) | 4 if profile is stock_1164 else (5 << 12) | 1)
    nimo_ota.unpack_ota(image)
    nimo_ota.require(image[:2] == b"\0\0" and struct.unpack_from("<I", image, 22)[0] == 1,
                     "Expected the original NIMO container header before labelling")
    result = bytearray(image)
    struct.pack_into("<I", result, 22, word)
    struct.pack_into(">I", result, 14, nimo_ota.crc(result[nimo_ota.OUTER_SIZE:]))
    return bytes(result)


def profile_for(revision):
    return stock_1164 if revision >= 17 else stock_1151


def build(source, strings, revision, out):
    nimo_ota.require(nimo_ota.sha(source) == strings["source"]["sha256"], "Source differs from the manifest")
    profile = profile_for(revision)
    nimo_ota.require(strings["source"]["sha256"] == profile.SHA256, "Wrong stock image for this revision")
    tag = f"v{profile.VERSION}-GLASSLYCFW/{revision}"
    edits = [dict(e, new=tag) if e["old"] == profile.VERSION_OLD else e for e in strings["edits"]]
    nimo_ota.require(any(e["old"] == profile.VERSION_OLD for e in edits), "Manifest lacks the version tag edit")
    layout, streams = nimo_ota.unpack_ota(source)
    rows = [s for s in streams if s["info"].get("partition_type") == APP_TYPE]
    nimo_ota.require(len(rows) == 1, "No unique application component")
    app = rows[0]
    nimo_ota.require(app["info"]["load_address_candidate"] == LOAD, "Unexpected application load address")
    stock = app["raw"][32:]
    body = bytearray(build_cfw.apply_edits(stock, edits))
    edited = bytes(body)

    origin = (LOAD + len(body) + 15) & ~15
    limit = LOAD - 32 + (app["info"]["flash_end"] - app["info"]["flash_start"]) - origin
    if profile is stock_1164:
        origin, limit = stock_1164.RUNTIME, stock_1164.FONT - stock_1164.RUNTIME
    blob, symbols, asm, breakdown, frames, scan = compile_runtime(origin, limit, revision, out, profile)
    nimo_ota.require(len(blob) <= limit, f"Runtime ({len(blob)} B) exceeds the {limit} B available")

    allowed = set()
    patches = []
    for patch in profile.DATA_PATCHES:
        at = patch["address"] - LOAD
        witness, new = bytes.fromhex(patch["witness"]), bytes.fromhex(patch["patched"])
        nimo_ota.require(len(witness) == len(new), f"{patch['name']}: length differs")
        nimo_ota.require(body[at:at + len(witness)] == witness, f"{patch['name']}: witness bytes differ")
        body[at:at + len(new)] = new
        allowed.update(range(at, at + len(new)))
        patches.append({"name": patch["name"], "address": hex(patch["address"]),
                        "witness": patch["witness"], "patched": patch["patched"]})

    hooks = []
    everywhere = branch_targets(disassemble(stock, LOAD))
    for hook in profile.HOOKS:
        at = hook["address"] - LOAD
        width = len(bytes.fromhex(hook["witness"]))
        nimo_ota.require(width == 8 or (width == 10 and hook["kind"] == "jump"), "Invalid hook width")
        nimo_ota.require(body[at:at + width].hex() == hook["witness"], f"{hook['name']}: witness bytes differ")
        start, length = hook["function"]
        inside = [(src, dst) for src, dst in branch_targets(disassemble(stock[start - LOAD:start - LOAD + length], start))
                  if hook["address"] < dst < hook["address"] + width]
        nimo_ota.require(not inside, f"{hook['name']}: stock branches land inside the hook: {inside}")
        anywhere = [(src, dst) for src, dst in everywhere if hook["address"] < dst < hook["address"] + width]
        nimo_ota.require(not anywhere, f"{hook['name']}: stock branches land inside the hook: {anywhere}")
        original = disassemble(stock[at:at + width], hook["address"])
        target = symbols[hook["target"]]
        body[at:at + width] = hook_bytes(hook, target) + (b"\x01\x00" if width == 10 else b"")
        allowed.update(range(at, at + width))
        patched = disassemble(bytes(body[at:at + width]), hook["address"])
        rd, link, base, decoded = decode_auipc_pair(patched)
        expected = ("t1", "zero", "t1") if hook["kind"] == "jump" else ("ra", "ra", "ra")
        nimo_ota.require((rd, link, base) == expected and decoded == target,
                         f"{hook['name']}: patched site decodes to {rd},{link},{base} -> {decoded:#x}")
        gate = gate_listing(asm, hook["target"], hook.get("listing", 24))
        replay = [g for g in gate if g in hook["replay"]]
        nimo_ota.require(replay == hook["replay"], f"{hook['name']}: gate does not replay {hook['replay']}: {gate}")
        hooks.append({"name": hook["name"], "kind": hook["kind"], "address": hex(hook["address"]),
                      "witness": hook["witness"], "patched": body[at:at + width].hex(),
                      "returns": hex(hook["address"] + 8) if hook["kind"] == "call" else None,
                      "target": hook["target"], "target_address": hex(target),
                      "stock_listing": [f"{a:#010x} {m} {o}" for a, m, o in original],
                      "patched_listing": [f"{a:#010x} {m} {o}" for a, m, o in patched],
                      "gate_listing": gate})
    data = check_data_patches(profile, body)
    framebuffers = check_framebuffers(profile, stock)

    font = None
    if profile is stock_1164:
        font = stock_1164.install(body, LOAD, blob, symbols)
        allowed.update(range(stock_1164.RECORDS - LOAD, stock_1164.FONT - LOAD + 8))
        new_body = bytes(body)
    else:
        new_body = bytes(body) + bytes(origin - LOAD - len(body)) + blob
    original = nimo_ota.replace_body(source, app["info"]["index"], new_body)
    image = label_cfw(original, profile)

    _, rebuilt = nimo_ota.unpack_ota(image)
    got = rebuilt[app["info"]["index"]]["raw"][32:]
    nimo_ota.require(got == new_body, "Rebuilt application body differs")
    changed = {i for i in range(len(edited)) if got[i] != edited[i]}
    nimo_ota.require(changed <= allowed, "Bytes outside the hooks and data patches changed")
    # The metadata row carries the new body size; every other stream is untouched.
    for index, stream in enumerate(rebuilt):
        if index == app["info"]["index"]:
            continue
        if profile is stock_1164:
            nimo_ota.require(stream["packed"] == streams[index]["packed"], f"Packed stream {index} changed")
        elif index != layout["metadata_row"]:
            nimo_ota.require(stream["raw"] == streams[index]["raw"], f"Stream {index} changed")

    report = {
        "revision": revision, "version_tag": tag, "source_sha256": nimo_ota.sha(source),
        "original_container_sha256": nimo_ota.sha(original), "ota_word": hex(struct.unpack_from("<I", image, 22)[0]),
        "output_sha256": nimo_ota.sha(image), "output_size": len(image),
        "runtime_origin": hex(origin), "runtime_bytes": len(blob), "runtime_room": limit,
        "runtime_free": limit - len(blob), "runtime_sha256": hashlib.sha256(blob).hexdigest(),
        "size_breakdown": breakdown, "largest_stack_frames": frames,
        "ram_block": [hex(profile.RAM_BLOCK[0]), hex(profile.RAM_BLOCK[1])], "crumbs": [hex(profile.CRUMBS[0]), hex(profile.CRUMBS[1])],
        "data_patches": patches, "data_checks": data,
        "isa": "rv32imc", "stack_chains": scan["stack"], "stack_chain_ui_max": scan["ui_max"],
        "stack_chain_router_max": scan["router_max"], "stack_chain_cycles": scan["stack_cycles"],
        "ui_task_stack": UI_TASK_STACK,
        "packet_wide_accesses": scan["packet_wide_accesses"],
        "hooks": hooks, "changed_body_bytes": len(changed), "framebuffers": framebuffers,
        "symbols": {k: hex(v) for k, v in sorted(symbols.items(), key=lambda kv: kv[1])},
        "string_edits": len(edits),
    }
    if font:
        report["compact_font"] = font
    (out / "build.json").write_text(json.dumps(report, indent=2) + "\n")
    return image, report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Stock OTA for the selected revision")
    parser.add_argument("revision", type=int)
    parser.add_argument("--strings", type=Path)
    parser.add_argument("--out", type=Path, default=ROOT / "captures/build", help="Build directory parent")
    parser.add_argument("--image", type=Path, help="Output image (default captures/firmware/nimo-glassly-cfw-<rev>-ota2.bin)")
    args = parser.parse_args()
    profile = profile_for(args.revision)
    strings = args.strings or ROOT / f"patches/glasslycfw-2/{profile.VERSION}.json"
    out = args.out / f"glasslycfw-{args.revision}"
    try:
        image, report = build(args.source.read_bytes(), json.loads(strings.read_text()), args.revision, out)
    except (ValueError, subprocess.CalledProcessError) as error:
        detail = getattr(error, "stderr", "") or ""
        parser.exit(1, f"error: {error}\n{detail}")
    target = args.image or ROOT / "captures/firmware" / f"nimo-glassly-cfw-{args.revision}-ota2.bin"
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(image)
    summary = {k: v for k, v in report.items() if k != "symbols"}
    print(json.dumps(summary, indent=2))
    print(f"wrote {target}")
    print(f"output sha256 {report['output_sha256']}")


if __name__ == "__main__":
    main()
