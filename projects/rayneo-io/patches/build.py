#!/usr/bin/env python3
"""
Compile the Glassly CFW patch module to Thumb-2 machine code for the RayNeo iO
AP core (Bestechnic BES2800, Cortex-M33 / Armv8-M Mainline), lay it out as a
single absolutely-linked blob with no cross linker, resolve its internal
relocations, and splice it into the stock `nuttx_ap.bin`.

This is the clang half of the build. It is imported by gen_patches.py, which
turns its output into the committed, compiler-free patches/cfw_patches.json.

Linking model
-------------
The module is appended after the stock image, 32-byte aligned, and absolutely
linked at that load address (module_va). clang emits:
  * R_ARM_THM_CALL / R_ARM_THM_JUMP24  intra-module BL/B.W  -> blob-relative
  * R_ARM_THM_MOVW_ABS_NC / MOVT_ABS   absolute movw/movt    -> module_va + off
  * R_ARM_ABS32                        absolute data word    -> module_va + off
All targets must be symbols defined inside the module; an undefined/external
reference (e.g. a firmware function referenced by name instead of through a
generated fw_syms.h literal) is a hard error. Firmware functions are called
through absolute function-pointer constants, never linked.
"""
import os, sys, json, struct, subprocess, hashlib

from bases import BASES
from firmware_version import version_ops

HERE = os.path.dirname(os.path.abspath(__file__))
OBJ_DIR = os.path.join(os.path.dirname(HERE), "obj")

BASE = 0x10190000
CAPACITY = 0x9F0000
SIZE_LIMIT = 9_600_000            # decimal 9.6 MB user ceiling
FOOTER = bytes.fromhex("1d3457be00001930")
MIC_GATE_STOCK = bytes.fromhex("80b5002000af80bd")
MIC_GATE_OPEN = bytes.fromhex("0120")
SHIM_NOPS = bytes.fromhex("00bf") * 3


class BuildError(Exception):
    pass


def _sha256(b):
    return hashlib.sha256(b).hexdigest()


def base_of(ap):
    for base in BASES:
        if _sha256(ap) == base.ap_sha256:
            return base
    raise BuildError("stock nuttx_ap.bin sha256 matches no supported Strix OS version")


def resolve_all(ap, base):
    resolved = []
    for alias, (address, site) in base.calls.items():
        if not address & 1 or ap[site - BASE:site - BASE + 4] != _branch_bytes(site, address, True):
            raise BuildError(f"{alias}: unexpected Thumb call at {site:#x}")
        resolved.append({"alias": alias, "address": address})
    for alias, (address, site) in {**base.pointers, **base.literals}.items():
        if struct.unpack_from("<I", ap, site - BASE)[0] != address:
            raise BuildError(f"{alias}: unexpected pointer at {site:#x}")
        if alias in base.pointers:
            if not address & 1:
                raise BuildError(f"{alias}: expected a Thumb function")
            resolved.append({"alias": alias, "address": address})
    for site in base.registry_literals:
        if struct.unpack_from("<I", ap, site - BASE)[0] != base.literals["rnlink_registry"][0]:
            raise BuildError("RNLink acquire and registration use different registries")
    return resolved


def generated_dir(base):
    return os.path.join(HERE, base.generated)


def write_fw_header(resolved, base):
    os.makedirs(generated_dir(base), exist_ok=True)
    lines = ["#pragma once"]
    for r in resolved:
        lines.append(f"#define FWA_{r['alias']} 0x{r['address']:08x}u")
    for alias, (address, _) in base.literals.items():
        lines.append(f"#define FWA_{alias} 0x{address:08x}")
    for name, value in base.layout.items():
        lines.append(f"#define CFW_BASE_{name} {value:#x}u")
    with open(os.path.join(generated_dir(base), "fw_syms.h"), "w") as f:
        f.write("\n".join(lines) + "\n")


R_ARM_ABS32 = 2
R_ARM_THM_CALL = 10
R_ARM_THM_JUMP24 = 30
R_ARM_THM_MOVW_ABS_NC = 47
R_ARM_THM_MOVT_ABS = 48

SHT_PROGBITS = 1
SHT_REL = 9
SHF_WRITE = 0x1
SHF_ALLOC = 0x2
SHF_EXECINSTR = 0x4

CLANG = "clang"
CFLAGS = [
    "--target=thumbv8m.main-none-eabi", "-mcpu=cortex-m33", "-mthumb", "-Os",
    "-ffreestanding", "-fno-builtin", "-fno-jump-tables", "-mno-unaligned-access",
    "-fno-unwind-tables", "-fno-asynchronous-unwind-tables",
    "-fno-stack-protector", "-std=c99", "-Wall", "-Wextra", "-Wno-unused-parameter",
    "-I", HERE,
]


def _parse_elf(path):
    d = open(path, "rb").read()
    if not (d[:4] == b"\x7fELF" and d[4] == 1 and d[5] == 1):
        raise BuildError("not ELF32-LE")
    (e_shoff,) = struct.unpack_from("<I", d, 0x20)
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", d, 0x2E)
    secs = []
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        name, typ, flags, addr, offset, size, link, info, align, entsz = \
            struct.unpack_from("<IIIIIIIIII", d, off)
        secs.append(dict(name=name, type=typ, flags=flags, offset=offset, size=size,
                         link=link, info=info, align=align, entsize=entsz))
    shstr = secs[e_shstrndx]
    for sec in secs:
        s = d[shstr["offset"] + sec["name"]:]
        sec["sname"] = s[:s.index(b"\0")].decode()
    return d, secs


def _section(secs, name):
    for s in secs:
        if s["sname"] == name:
            return s
    return None


def _is_rodata(sec):
    return (sec["type"] == SHT_PROGBITS and (sec["flags"] & SHF_ALLOC)
            and not (sec["flags"] & (SHF_WRITE | SHF_EXECINSTR)))


def _thumb_branch(blob, off, target):
    """Rewrite the Thumb-2 BL/B.W at blob[off:off+4] to reach blob offset target."""
    hw2_old = blob[off + 2] | (blob[off + 3] << 8)
    disp = target - (off + 4)
    if disp % 2 or not (-(1 << 24) <= disp < (1 << 24)):
        raise BuildError(f"branch at {off:#x} -> {target:#x} out of Thumb range")
    imm = (disp >> 1) & 0xFFFFFF
    S = (imm >> 23) & 1
    i1 = (imm >> 22) & 1
    i2 = (imm >> 21) & 1
    imm10 = (imm >> 11) & 0x3FF
    imm11 = imm & 0x7FF
    j1 = (~(i1 ^ S)) & 1
    j2 = (~(i2 ^ S)) & 1
    hw1 = 0xF000 | (S << 10) | imm10
    hw2 = (hw2_old & 0xD000) | (j1 << 13) | (j2 << 11) | imm11
    blob[off:off + 4] = bytes([hw1 & 0xFF, hw1 >> 8, hw2 & 0xFF, hw2 >> 8])


def _movwt_get_imm(hw1, hw2):
    imm4 = hw1 & 0xF
    i = (hw1 >> 10) & 1
    imm3 = (hw2 >> 12) & 7
    imm8 = hw2 & 0xFF
    return (imm4 << 12) | (i << 11) | (imm3 << 8) | imm8


def _movwt_set_imm(hw1, hw2, val):
    val &= 0xFFFF
    imm4 = (val >> 12) & 0xF
    i = (val >> 11) & 1
    imm3 = (val >> 8) & 7
    imm8 = val & 0xFF
    hw1 = (hw1 & ~((1 << 10) | 0xF)) | (i << 10) | imm4
    hw2 = (hw2 & ~((7 << 12) | 0xFF)) | (imm3 << 12) | imm8
    return hw1, hw2


def _resolve_movwt_abs(blob, off, sym_abs, high):
    hw1 = blob[off] | (blob[off + 1] << 8)
    hw2 = blob[off + 2] | (blob[off + 3] << 8)
    addend = _movwt_get_imm(hw1, hw2)
    if addend:
        raise BuildError(f"movw/movt at {off:#x} has non-zero addend {addend:#x}; "
                         "only plain symbol addresses are supported")
    result = sym_abs & 0xFFFFFFFF
    val = (result >> 16) & 0xFFFF if high else result & 0xFFFF
    hw1, hw2 = _movwt_set_imm(hw1, hw2, val)
    blob[off:off + 4] = bytes([hw1 & 0xFF, hw1 >> 8, hw2 & 0xFF, hw2 >> 8])


def compile_blob(src, module_va, base):
    """Compile `src` and return (blob, funcs) where blob is the absolutely-linked
    module image (.text then .rodata) and funcs maps name -> blob offset (Thumb)."""
    os.makedirs(OBJ_DIR, exist_ok=True)
    obj = os.path.join(OBJ_DIR, f"patches_main-{base.version}.o")
    subprocess.run([CLANG, *CFLAGS, "-I", generated_dir(base), "-c", src, "-o", obj], check=True)
    d, secs = _parse_elf(obj)

    text = _section(secs, ".text")
    if text is None:
        raise BuildError("no .text section")
    text_idx = secs.index(text)

    # Reject writable/zero-init data: all mutable state must live on the heap.
    for s in secs:
        if s["type"] == SHT_PROGBITS and (s["flags"] & SHF_WRITE) and s["size"]:
            raise BuildError(f"section {s['sname']} is writable with {s['size']} bytes; "
                             "the module must have no .data (use the heap singleton)")
        if s["sname"].startswith(".bss") and s["size"]:
            raise BuildError(f"section {s['sname']} has {s['size']} BSS bytes; no zero-init globals allowed")

    blob = bytearray(d[text["offset"]:text["offset"] + text["size"]])
    placed = {text_idx: 0}
    for i, s in enumerate(secs):
        if i == text_idx or not _is_rodata(s):
            continue
        align = max(s["align"], 1)
        while len(blob) % align:
            blob.append(0)
        placed[i] = len(blob)
        blob += d[s["offset"]:s["offset"] + s["size"]]

    symtab = _section(secs, ".symtab")
    strtab = secs[symtab["link"]]
    syms = []
    for i in range(symtab["size"] // 16):
        o = symtab["offset"] + i * 16
        st_name, st_value, st_size, st_info, st_other, st_shndx = struct.unpack_from("<IIIBBH", d, o)
        nm = d[strtab["offset"] + st_name:]
        nm = nm[:nm.index(b"\0")].decode()
        syms.append(dict(name=nm, value=st_value, size=st_size, typ=st_info & 0xF, shndx=st_shndx))

    bad = []
    for rs in secs:
        if rs["type"] != SHT_REL and not rs["sname"].startswith(".rela"):
            continue
        tgt = rs["info"]
        if tgt not in placed:
            continue  # relocs for discarded sections (.ARM.exidx, debug) — ignore
        ent = 12 if rs["sname"].startswith(".rela") else 8
        for i in range(rs["size"] // ent):
            r_offset, r_info = struct.unpack_from("<II", d, rs["offset"] + i * ent)
            r_type = r_info & 0xFF
            sym = syms[r_info >> 8]
            wpos = placed[tgt] + r_offset
            if sym["shndx"] not in placed:
                bad.append(f"  {rs['sname']}+{r_offset:#x} type={r_type} -> {sym['name']!r}: "
                           "external/undefined (call firmware via fw_syms.h literals)")
                continue
            # A Thumb STT_FUNC symbol already carries bit 0 in st_value (ARM ELF
            # ABI); strip it before computing the address and re-add it once for
            # absolute references, or every callback pointer lands even and one
            # byte past the function start.
            is_func = sym["typ"] == 2
            sym_blob = placed[sym["shndx"]] + (sym["value"] & ~1 if is_func else sym["value"])
            thumb_bit = 1 if is_func else 0
            if r_type in (R_ARM_THM_CALL, R_ARM_THM_JUMP24) and tgt == text_idx:
                _thumb_branch(blob, wpos, sym_blob)
            elif r_type in (R_ARM_THM_MOVW_ABS_NC, R_ARM_THM_MOVT_ABS):
                _resolve_movwt_abs(blob, wpos, module_va + sym_blob + thumb_bit, high=(r_type == R_ARM_THM_MOVT_ABS))
            elif r_type == R_ARM_ABS32:
                addend = struct.unpack_from("<I", blob, wpos)[0]
                struct.pack_into("<I", blob, wpos, (module_va + sym_blob + thumb_bit + addend) & 0xFFFFFFFF)
            else:
                bad.append(f"  {rs['sname']}+{r_offset:#x} type={r_type} -> {sym['name']!r}: unsupported")
    if bad:
        raise BuildError(f"{src}: unresolvable relocation(s):\n" + "\n".join(bad))

    funcs = {}
    for s in syms:
        if s["typ"] == 2 and s["shndx"] == text_idx and s["name"]:
            funcs[s["name"]] = s["value"] & ~1
    return bytes(blob), funcs


# ================================ AP assembly ================================
def _branch_bytes(site_va, target_va, link):
    """Encode a Thumb-2 BL (link) or B.W to target_va at site_va."""
    delta = (target_va & ~1) - (site_va + 4)
    if delta % 2 or not (-(1 << 24) <= delta < (1 << 24)):
        raise BuildError("hook branch out of range")
    bits = delta & 0x1FFFFFF
    s = (bits >> 24) & 1
    i1 = (bits >> 23) & 1
    i2 = (bits >> 22) & 1
    j1 = 1 ^ (i1 ^ s)
    j2 = 1 ^ (i2 ^ s)
    return struct.pack("<HH", 0xF000 | (s << 10) | ((bits >> 12) & 0x3FF),
                       (0xD000 if link else 0x9000) | (j1 << 13) | (j2 << 11) | ((bits >> 1) & 0x7FF))


def build_ap(ap, src=None):
    """Produce the patched AP and the (offset, old, new, desc) op list that
    reproduces it from the stock image. `ap` is the stock nuttx_ap.bin bytes."""
    base = base_of(ap)
    if len(ap) != base.ap_length or ap[-8:] != FOOTER:
        raise BuildError("stock AP length/footer unexpected")
    if src is None:
        src = os.path.join(HERE, "patches_main.c")

    resolved = resolve_all(ap, base)
    write_fw_header(resolved, base)

    module_at = (len(ap) + 31) & ~31
    module_va = BASE + module_at
    blob, funcs = compile_blob(src, module_va, base)

    ops, hooks = [], []

    def patch(site, old, new, desc):
        at = site - BASE
        if ap[at:at + len(old)] != old:
            raise BuildError(f"{desc}: stock bytes mismatch at {site:#x}")
        ops.append({"offset": at, "old": old.hex(), "new": new.hex(), "desc": desc})
        hooks.append({"site": hex(site), "len": len(old), "old": old.hex(), "new": new.hex(), "purpose": desc})

    def call(site, func):
        if func not in funcs:
            raise BuildError(f"module does not export {func}")
        return _branch_bytes(site, (module_va + funcs[func]) | 1, link=True)

    if base.shim:
        site, stock = base.shim
        patch(site, stock, call(site, "cfw_register_shim") + SHIM_NOPS,
              "LinkMonitor::registerLinkCallback -> cfw_register_shim (registers the 0xF0 receiver)")
        # An even receiver address faults the RNLink thread on the first frame.
        if struct.pack("<I", (module_va + funcs["cfw_rx_data"]) | 1) not in blob:
            raise BuildError("module does not hold the Thumb address of cfw_rx_data")
    for site, target, func, desc in base.branches:
        patch(site, _branch_bytes(site, target, link=True), call(site, func), desc)
    for site in base.lcdc_sites:
        patch(site, _branch_bytes(site, base.lcdc_target, link=True), call(site, "cfw_lcdc_hook"),
              "rayneo_pandisp_exec: bl rayneo_lcdc_layer_update -> cfw_lcdc_hook (display present and panel power)")
    if base.mic_gate:
        at = base.mic_gate - BASE
        if ap[at:at + len(MIC_GATE_STOCK)] != MIC_GATE_STOCK:
            raise BuildError("isRemoteAudioStreamAllowed is not the expected `return 0` stub")
        patch(base.mic_gate + 2, MIC_GATE_STOCK[2:4], MIC_GATE_OPEN,
              "StateMonitorAdapter::isRemoteAudioStreamAllowed: return 1 (remote mic stream allowed)")
    ops.extend(version_ops(ap, base))

    ops.append({"offset": len(ap) - len(FOOTER), "old": FOOTER.hex(), "new": "00" * len(FOOTER),
                "desc": "zero the old build-info footer slot before the appended module"})
    tail = bytearray(module_at - len(ap)) + blob
    while len(tail) % 4:
        tail.append(0)
    tail += FOOTER
    ops.append({"offset": len(ap), "old": "", "new": bytes(tail).hex(),
                "desc": f"append CFW module ({len(blob)} B) 32-aligned at {module_va:#x} + relocated footer"})

    patched = _apply(ap, ops)
    if len(patched) > SIZE_LIMIT or len(patched) > CAPACITY:
        raise BuildError(f"patched AP {len(patched)} bytes exceeds the size ceiling")
    if patched[:16] != ap[:16] or patched[-8:] != FOOTER:
        raise BuildError("header or relocated footer wrong after assembly")

    info = {
        "base": base, "module_va": module_va, "module_at": module_at, "blob_len": len(blob),
        "patched_len": len(patched), "resolved": resolved, "hooks": hooks,
    }
    return patched, ops, info


def _apply(img, ops):
    """Local copy of the apply logic so build_ap can self-check (apply_patches.py
    is the committed, standalone replayer)."""
    buf = bytearray(img)
    for op in ops:
        o = op["offset"]
        old = bytes.fromhex(op.get("old", ""))
        new = bytes.fromhex(op["new"])
        if old:
            if bytes(buf[o:o + len(old)]) != old:
                raise BuildError(f"apply: stale bytes at {o:#x}")
            buf[o:o + len(new)] = new
        else:
            if o != len(buf):
                raise BuildError(f"apply: append offset {o:#x} != length {len(buf):#x}")
            buf.extend(new)
    return bytes(buf)


def main():
    import argparse
    ap_arg = argparse.ArgumentParser()
    ap_arg.add_argument("stock_ap")
    ap_arg.add_argument("-o", "--out")
    a = ap_arg.parse_args()
    ap = open(a.stock_ap, "rb").read()
    try:
        patched, ops, info = build_ap(ap)
    except BuildError as e:
        print("FAIL:", e, file=sys.stderr)
        sys.exit(1)
    print(f"OK: module {info['blob_len']} B @ {info['module_va']:#x}, "
          f"patched AP {info['patched_len']} B, {len(info['resolved'])} symbols verified")
    if a.out:
        open(a.out, "wb").write(patched)
        print(f"wrote {a.out}")


if __name__ == "__main__":
    main()
