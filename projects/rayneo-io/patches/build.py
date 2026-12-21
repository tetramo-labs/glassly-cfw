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

HERE = os.path.dirname(os.path.abspath(__file__))
GEN_DIR = os.path.join(HERE, "generated")
OBJ_DIR = os.path.join(os.path.dirname(HERE), "obj")

BASE = 0x10190000
CAPACITY = 0x9F0000
SIZE_LIMIT = 9_600_000            # decimal 9.6 MB user ceiling
FOOTER = bytes.fromhex("1d3457be00001930")
AP_SHA = "3715502086e5f3289497989ae5242dca63d0195ca6438b86054415a30a303ea2"

FUNCTION_CALLS = {
    "launcher_handle_head": (0x10592499, 0x10592D6E),
    "monitor_manager_sysstate": (0x105918B1, 0x105761F0),
    "sysstate_apply_wakeup": (0x1058045D, 0x105804E4),
    "sysstate_headup_screen_on": (0x1057FA25, 0x10580E7C),
    "focus_mode_instance": (0x1058FD59, 0x10554E02),
    "focus_mode_enabled": (0x1058FD99, 0x10554E06),
    "neck_debug_head_up": (0x1062B405, 0x105257A0),
    "neck_debug_head_down": (0x1062B451, 0x10525718),
    "preference_read": (0x106F5579, 0x10794AAA),
    "preference_write": (0x106F5509, 0x1079580C),
    "memalign": (0x104B17C9, 0x1060D6F0),
    "free": (0x104B0361, 0x10453576),
    "message_processor_send": (0x106F1F8D, 0x10559F88),
    "message_processor_register_c_handler": (0x106F1DA1, 0x105DEB86),
    "os_get_tick_count": (0x106F48FD, 0x1059CCAC),
    "lv_timer_create": (0x104D3B31, 0x104CE5F8),
    "lv_timer_delete": (0x104D3C09, 0x104D3DBE),
    "lv_display_get_default": (0x105405AD, 0x104D70E4),
    "lv_display_get_screen_active": (0x10540A21, 0x1053A35A),
    "lv_obj_create_ex": (0x10538421, 0x104E224C),
    "lv_obj_delete": (0x1053E88D, 0x104DEF1A),
    "lv_obj_set_size": (0x10539ECF, 0x104DC1B0),
    "lv_obj_set_pos": (0x10539E51, 0x10539FC6),
    "lv_obj_add_flag": (0x10538943, 0x104D94AC),
    "lv_obj_remove_flag": (0x1053847D, 0x104D94B6),
    "lv_obj_remove_style_all": (0x1053D365, 0x105388FC),
    "lv_obj_set_scrollbar_mode": (0x1053B3B7, 0x104E8772),
    "lv_obj_invalidate": (0x1053A493, 0x104D96B8),
    "lv_obj_align": (0x10539FB1, 0x104DFB32),
    "lv_obj_set_style_bg_color": (0x1053DD07, 0x105410D8),
    "lv_obj_set_style_bg_opa": (0x1053DD27, 0x10592624),
    "lv_canvas_create": (0x107CCC89, 0x1060D358),
    "lv_canvas_set_buffer": (0x107CCCA5, 0x1060D36A),
    "lv_draw_buf_width_to_stride": (0x104C6361, 0x104C618C),
    "lv_label_create": (0x104E0DC9, 0x104DC17A),
    "lv_label_set_text": (0x104E0DE5, 0x104E101C),
    "lv_obj_set_style_text_color": (0x1053E129, 0x105926AC),
    "lv_obj_add_event_cb": (0x1053964D, 0x104DBED4),
    "lv_event_get_code": (0x104D0C99, 0x10459188),
    "lv_event_get_key": (0x105399A9, 0x104D9CC8),
    "lv_event_get_user_data": (0x104D0CAD, 0x104DC316),
    "inflateInit2_": (0x108370C5, 0x10836C72),
    "inflate": (0x10837161, 0x1083684E),
    "inflateEnd": (0x10838141, 0x10836906),
    "launcher_is_business_idle": (0x10576631, 0x108136F6),
    "monitor_manager_instance": (0x10590EB5, 0x1056FBC4),
    "monitor_manager_input": (0x105918A1, 0x1056FBC8),
    "monitor_manager_link": (0x105918A9, 0x10576240),
    "applist_show": (0x106AD63B, 0x106AAF48),
    "board_show": (0x106B2159, 0x106AAE82),
    "input_register_wheel": (0x10578C09, 0x106B94D2),
    "input_unregister_wheel": (0x10578CD1, 0x106B950A),
    "btn_register": (0x10844785, 0x1084292E),
    "display_reg_screen_cb": (0x108423ED, 0x1060FD64),
    "screen_power_force_off": (0x108438C1, 0x108421C2),
    "sensor_register_sync_imu_mag": (0x10630B17, 0x1069CEEA),
    "sensor_start_sync_imu_mag": (0x10630B35, 0x1069CEF2),
    "sensor_unregister_sync_imu_mag": (0x10630B27, 0x1069CEE2),
    "display_is_screen_on": (0x108421DB, 0x1060FC9E),
    "i18n_get_text": (0x106FB709, 0x1055D812),
    "i18n_text_for_language": (0x106FB9A9, 0x106B78EA),
    "ancs_notification_handler": (0x10807289, 0x10807AF4),
    "display_report_activity": (0x1060FD55, 0x106174C0),
    "lv_display_get_driver_data": (0x105417D5, 0x106112C4),
    "ioctl": (0x1093192B, 0x104A7C1A),
    "lcdc_dual_update_full": (0x1061EB7D, 0x1061F9BE),
    "lcdc_cache_sync": (0x1045551D, 0x1061DC92),
    "lcdc_layer_update": (0x1061EE19, 0x10620F76),
    "lcdc_trywaitforirq_timeout": (0x1061E5C9, 0x10617AEC),
    "lcdc_update_self": (0x1061F945, 0x108493A4),
    "fb_get_power": (0x10621D7D, 0x1061EE3A),
    "fb_power_done": (0x10620CF5, 0x1062120E),
    "fb_left_parallax": (0x1062162D, 0x10529938),
    "fb_right_parallax": (0x1062163D, 0x10529944),
    "fb_depth_mode": (0x1062160D, 0x1061F060),
    "fb_disp_mode": (0x10621249, 0x1061EED0),
    "fb_pan_yoffset": (0x106216C9, 0x1061EFE8),
    "lcdc_clear_display": (0x1061ED79, 0x1061F030),
    "lcdc_update_depth_col_offset": (0x1061E405, 0x1061ED26),
    "logger_log": (0x105374C5, 0x1054D206),
    "mallinfo": (0x1098F695, 0x1097F81E),
}
FUNCTION_POINTERS = {
    "rnlink_if_register_callback": (0x1068DE8D, 0x103B5AF4),
    "rnlink_if_send_payload": (0x1068E901, 0x103B5AFC),
    "rnlink_paired_status": (0x10625051, 0x1041C494),
}
DATA_LITERALS = {
    "BTN_LIST_HEAD": (0x19D8B18C, 0x10844778),
    "NECK_MANAGER_FLAGS": (0x19711210, 0x1062BB6C),
    "NECK_HEAD_UP_HANDLER": (0x197111A8, 0x1062A8C0),
    "NECK_HEAD_DOWN_HANDLER": (0x197111A4, 0x1062A908),
    "NECK_THRESHOLD": (0x197111B0, 0x1062A9F4),
    "NECK_THRESHOLD_PENDING": (0x197111B4, 0x1062A9F0),
    "NECK_BOUND": (0x197111B5, 0x1062A9E8),
    "SM_STATE": (0x1970E2C2, 0x10624AD0),
    "G4_LEFT": (0x20290040, 0x1061ECA4),
    "G4_RIGHT": (0x2027B5C0, 0x1061ECA8),
    "LCDC_STATE": (0x1824A7E0, 0x1061F0EC),
    "LCDC_FRAME_PENDING": (0x1824A8B2, 0x1061F0F0),
    "launcher_table": (0x195E51B0, 0x1057CD7C),
    "launcher_callback": (0x1057C4DD, 0x1057CD80),
    "rnlink_registry": (0x1978E418, 0x1068DF3C),
}
SHIM_SITE = 0x1057CCEA
SHIM_STOCK = bytes.fromhex("00242348244b84610360")
HEAD_SITE = 0x10592D6E
HEAD_STOCK_TARGET = 0x10592499
APPLIST_SITE = 0x106AAF48
APPLIST_STOCK_TARGET = 0x106AD63B
BOARD_SITE = 0x106AAE82
BOARD_STOCK_TARGET = 0x106B2159
ANCS_SITE = 0x10807AF4
ANCS_STOCK_TARGET = 0x10807289
LCDC_SITES = [0x10620F76, 0x1062102C]
LCDC_STOCK_TARGET = 0x1061EE19
I18N_GET_TEXT = 0x106FB709
I18N_REGISTER_LABEL = 0x106FBCDD
HINT_SITES = [
    (0x1069ED62, I18N_GET_TEXT, "cfw_disconnect_hint", "DisconnectView::ensureHintLabel: bl I18nManager::GetText -> cfw_disconnect_hint (connect screen text)"),
    (0x1069EDB6, I18N_REGISTER_LABEL, "cfw_hint_unregistered", "DisconnectView::ensureHintLabel: bl I18nManager::RegisterLabel -> cfw_hint_unregistered (keep our text)"),
    # SetupView::init: the pairing screen's four labels (hint1, hint2, hint3, disconnect)
    (0x106BB5EE, I18N_GET_TEXT, "cfw_disconnect_hint", "SetupView::init hint1: bl I18nManager::GetText -> cfw_disconnect_hint"),
    (0x106BB64A, I18N_REGISTER_LABEL, "cfw_hint_unregistered", "SetupView::init hint1: bl I18nManager::RegisterLabel -> cfw_hint_unregistered"),
    (0x106BB6EC, I18N_GET_TEXT, "cfw_disconnect_hint", "SetupView::init hint2: bl I18nManager::GetText -> cfw_disconnect_hint"),
    (0x106BB744, I18N_REGISTER_LABEL, "cfw_hint_unregistered", "SetupView::init hint2: bl I18nManager::RegisterLabel -> cfw_hint_unregistered"),
    (0x106BB758, I18N_GET_TEXT, "cfw_disconnect_hint", "SetupView::init hint3: bl I18nManager::GetText -> cfw_disconnect_hint"),
    (0x106BB7B0, I18N_REGISTER_LABEL, "cfw_hint_unregistered", "SetupView::init hint3: bl I18nManager::RegisterLabel -> cfw_hint_unregistered"),
    (0x106BB872, I18N_GET_TEXT, "cfw_disconnect_hint", "SetupView::init disconnect: bl I18nManager::GetText -> cfw_disconnect_hint"),
    (0x106BB8CC, I18N_REGISTER_LABEL, "cfw_hint_unregistered", "SetupView::init disconnect: bl I18nManager::RegisterLabel -> cfw_hint_unregistered"),
    # BondView: the pairing screen's title shows the Bluetooth name; both label updates become ours
    (0x106B784C, 0x104E0DE5, "cfw_bond_name_label", "BondView::updateDeviceNameLabel: bl lv_label_set_text -> cfw_bond_name_label (title)"),
    (0x106B7804, 0x104E0DE5, "cfw_bond_name_label", "BondView::updateStep1GlassName: bl lv_label_set_text -> cfw_bond_name_label (title)"),
    # BondView::getLocalizedText: no carousel language, English Glassly texts
    (0x106B78D4, 0x106B788D, "cfw_bond_language", "BondView::getLocalizedText: bl getActiveTextLanguage -> cfw_bond_language (no language carousel)"),
    (0x106B78E0, I18N_GET_TEXT, "cfw_bond_text", "BondView::getLocalizedText: bl I18nManager::GetText -> cfw_bond_text (English, Glassly wording)"),
]


class BuildError(Exception):
    pass


def _sha256(b):
    return hashlib.sha256(b).hexdigest()


def resolve_all(ap):
    resolved = []
    for alias, (address, site) in FUNCTION_CALLS.items():
        if not address & 1 or ap[site - BASE:site - BASE + 4] != _branch_bytes(site, address, True):
            raise BuildError(f"{alias}: unexpected Thumb call at {site:#x}")
        resolved.append({"alias": alias, "address": address})
    for alias, (address, site) in {**FUNCTION_POINTERS, **DATA_LITERALS}.items():
        if struct.unpack_from("<I", ap, site - BASE)[0] != address:
            raise BuildError(f"{alias}: unexpected pointer at {site:#x}")
        if alias in FUNCTION_POINTERS:
            if not address & 1:
                raise BuildError(f"{alias}: expected a Thumb function")
            resolved.append({"alias": alias, "address": address})
    if struct.unpack_from("<I", ap, 0x1068DE88 - BASE)[0] != DATA_LITERALS["rnlink_registry"][0]:
        raise BuildError("RNLink acquire and registration use different registries")
    return resolved


def write_fw_header(resolved):
    os.makedirs(GEN_DIR, exist_ok=True)
    lines = ["#pragma once"]
    for r in resolved:
        lines.append(f"#define FWA_{r['alias']} 0x{r['address']:08x}u")
    for alias, (address, _) in DATA_LITERALS.items():
        lines.append(f"#define FWA_{alias} 0x{address:08x}")
    with open(os.path.join(GEN_DIR, "fw_syms.h"), "w") as f:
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
    "-I", HERE, "-I", GEN_DIR,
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


def compile_blob(src, module_va):
    """Compile `src` and return (blob, funcs) where blob is the absolutely-linked
    module image (.text then .rodata) and funcs maps name -> blob offset (Thumb)."""
    os.makedirs(OBJ_DIR, exist_ok=True)
    obj = os.path.join(OBJ_DIR, "patches_main.o")
    subprocess.run([CLANG, *CFLAGS, "-c", src, "-o", obj], check=True)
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
    base = {text_idx: 0}
    for i, s in enumerate(secs):
        if i == text_idx or not _is_rodata(s):
            continue
        align = max(s["align"], 1)
        while len(blob) % align:
            blob.append(0)
        base[i] = len(blob)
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
        if tgt not in base:
            continue  # relocs for discarded sections (.ARM.exidx, debug) — ignore
        ent = 12 if rs["sname"].startswith(".rela") else 8
        for i in range(rs["size"] // ent):
            r_offset, r_info = struct.unpack_from("<II", d, rs["offset"] + i * ent)
            r_type = r_info & 0xFF
            sym = syms[r_info >> 8]
            wpos = base[tgt] + r_offset
            if sym["shndx"] not in base:
                bad.append(f"  {rs['sname']}+{r_offset:#x} type={r_type} -> {sym['name']!r}: "
                           "external/undefined (call firmware via fw_syms.h literals)")
                continue
            # A Thumb STT_FUNC symbol already carries bit 0 in st_value (ARM ELF
            # ABI); strip it before computing the address and re-add it once for
            # absolute references, or every callback pointer lands even and one
            # byte past the function start.
            is_func = sym["typ"] == 2
            sym_blob = base[sym["shndx"]] + (sym["value"] & ~1 if is_func else sym["value"])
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
    if _sha256(ap) != AP_SHA:
        raise BuildError("stock nuttx_ap.bin sha256 mismatch")
    if len(ap) != 9381736 or ap[-8:] != FOOTER:
        raise BuildError("stock AP length/footer unexpected")
    if src is None:
        src = os.path.join(HERE, "patches_main.c")

    resolved = resolve_all(ap)
    write_fw_header(resolved)

    footer_at = len(ap) - 8
    module_at = (len(ap) + 31) & ~31
    module_va = BASE + module_at

    blob, funcs = compile_blob(src, module_va)
    for need in ("cfw_register_shim", "cfw_rx_data"):
        if need not in funcs:
            raise BuildError(f"module does not export {need}")

    # --- verify + build the hook patches ---
    ops = []

    def off(va):
        return va - BASE

    # 2. Launcher registration shim: inline sequence -> bl cfw_register_shim.
    if ap[off(SHIM_SITE):off(SHIM_SITE) + len(SHIM_STOCK)] != SHIM_STOCK:
        raise BuildError("registration shim stock bytes mismatch")
    shim_va = (module_va + funcs["cfw_register_shim"]) | 1
    shim_new = _branch_bytes(SHIM_SITE, shim_va, link=True) + bytes.fromhex("00bf") * 3
    # The RNLink callback table must hold the Thumb address of cfw_rx_data; an
    # even value faults the RNLink thread on the first business-0xF0 frame.
    want_rx = (module_va + funcs["cfw_rx_data"]) | 1
    if struct.pack("<I", want_rx) not in blob:
        raise BuildError(f"module does not hold the Thumb address of cfw_rx_data ({want_rx:#x})")
    ops.append({"offset": off(SHIM_SITE), "old": SHIM_STOCK.hex(), "new": shim_new.hex(),
                "desc": "LinkMonitor::registerLinkCallback -> cfw_register_shim (registers the 0xF0 receiver)"})

    # 2b. ANCS relay: retarget the stock bl to cfw_ancs_hook.
    ancs_stock = _branch_bytes(ANCS_SITE, ANCS_STOCK_TARGET, link=True)
    if ap[off(ANCS_SITE):off(ANCS_SITE) + 4] != ancs_stock:
        raise BuildError("ANCS hook site is not `bl handleAncsNotificationReceived`")
    ancs_new = _branch_bytes(ANCS_SITE, (module_va + funcs["cfw_ancs_hook"]) | 1, link=True)
    ops.append({"offset": off(ANCS_SITE), "old": ancs_stock.hex(), "new": ancs_new.hex(),
                "desc": "NotificationMessageHandler::handleMessage: bl handleAncsNotificationReceived -> cfw_ancs_hook (ANCS relay)"})

    head_stock = _branch_bytes(HEAD_SITE, HEAD_STOCK_TARGET, link=True)
    if ap[off(HEAD_SITE):off(HEAD_SITE) + 4] != head_stock:
        raise BuildError("head hook site is not `bl LauncherThreadMsgHandler::handleHeadUpDownEvent`")
    head_new = _branch_bytes(HEAD_SITE, (module_va + funcs["cfw_head_hook"]) | 1, link=True)
    ops.append({"offset": off(HEAD_SITE), "old": head_stock.hex(), "new": head_new.hex(),
                "desc": "LauncherThreadMsgHandler::handleMessage -> cfw_head_hook (relay before stock rebond gate)"})

    applist_stock = _branch_bytes(APPLIST_SITE, APPLIST_STOCK_TARGET, link=True)
    if ap[off(APPLIST_SITE):off(APPLIST_SITE) + 4] != applist_stock:
        raise BuildError("app list hook site is not `bl AppListView::show`")
    applist_new = _branch_bytes(APPLIST_SITE, (module_va + funcs["cfw_applist_show"]) | 1, link=True)
    ops.append({"offset": off(APPLIST_SITE), "old": applist_stock.hex(), "new": applist_new.hex(),
                "desc": "ViewManager::onEnterState: bl AppListView::show -> cfw_applist_show (no launcher home while linked)"})
    board_stock = _branch_bytes(BOARD_SITE, BOARD_STOCK_TARGET, link=True)
    if ap[off(BOARD_SITE):off(BOARD_SITE) + 4] != board_stock:
        raise BuildError("board hook site is not `bl BoardView::show`")
    board_new = _branch_bytes(BOARD_SITE, (module_va + funcs["cfw_board_show"]) | 1, link=True)
    ops.append({"offset": off(BOARD_SITE), "old": board_stock.hex(), "new": board_new.hex(),
                "desc": "ViewManager::onEnterState: bl BoardView::show -> cfw_board_show (no launcher board while linked)"})

    # 2c. Display present: retarget both layer_update calls in pandisp_exec.
    lcdc_hooks = []
    for site in LCDC_SITES:
        stock = _branch_bytes(site, LCDC_STOCK_TARGET, link=True)
        if ap[off(site):off(site) + 4] != stock:
            raise BuildError(f"LCDC hook site {site:#x} is not `bl rayneo_lcdc_layer_update`")
        new = _branch_bytes(site, (module_va + funcs["cfw_lcdc_hook"]) | 1, link=True)
        ops.append({"offset": off(site), "old": stock.hex(), "new": new.hex(),
                    "desc": f"rayneo_pandisp_exec @{site:#x}: bl rayneo_lcdc_layer_update -> cfw_lcdc_hook (display present)"})
        lcdc_hooks.append({"site": hex(site), "len": 4, "old": stock.hex(), "new": new.hex(),
                           "purpose": "call cfw_lcdc_hook instead of rayneo_lcdc_layer_update (forwards unless the module holds a frame)"})

    # 2d. Connect screen: the hint label's text and its i18n registration.
    for site, stock_target, func, desc in HINT_SITES:
        stock = _branch_bytes(site, stock_target, link=True)
        if ap[off(site):off(site) + 4] != stock:
            raise BuildError(f"hint site {site:#x} is not the expected bl")
        new = _branch_bytes(site, (module_va + funcs[func]) | 1, link=True)
        ops.append({"offset": off(site), "old": stock.hex(), "new": new.hex(), "desc": desc})
        lcdc_hooks.append({"site": hex(site), "len": 4, "old": stock.hex(), "new": new.hex(), "purpose": desc})

    # 3. Relocate the build-info footer and append the module 32-byte aligned.
    pad = module_at - len(ap)
    ops.append({"offset": footer_at, "old": FOOTER.hex(), "new": ("00" * len(FOOTER)),
                "desc": "zero the old build-info footer slot before the appended module"})
    tail = bytearray(pad) + blob
    while len(tail) % 4:
        tail.append(0)
    tail += FOOTER
    ops.append({"offset": len(ap), "old": "", "new": bytes(tail).hex(),
                "desc": f"append CFW module ({len(blob)} B) 32-aligned at {module_va:#x} + relocated footer"})

    # --- materialize the patched image and sanity-check it ---
    patched = _apply(ap, ops)
    if len(patched) > SIZE_LIMIT or len(patched) > CAPACITY:
        raise BuildError(f"patched AP {len(patched)} bytes exceeds the size ceiling")
    if patched[:16] != ap[:16] or patched[-8:] != FOOTER:
        raise BuildError("header or relocated footer wrong after assembly")

    info = {
        "module_va": module_va, "module_at": module_at, "blob_len": len(blob),
        "patched_len": len(patched), "resolved": resolved,
        "hooks": [{"site": hex(SHIM_SITE), "len": len(SHIM_STOCK),
                   "old": SHIM_STOCK.hex(), "new": shim_new.hex(),
                   "purpose": "call cfw_register_shim from LinkMonitor::registerLinkCallback"},
                  {"site": hex(ANCS_SITE), "len": 4, "old": ancs_stock.hex(), "new": ancs_new.hex(),
                   "purpose": "call cfw_ancs_hook instead of handleAncsNotificationReceived (tail-calls it)"},
                  {"site": hex(HEAD_SITE), "len": 4, "old": head_stock.hex(), "new": head_new.hex(),
                   "purpose": "relay head up/down on the launcher thread and preserve stock handling"},
                  {"site": hex(APPLIST_SITE), "len": 4, "old": applist_stock.hex(), "new": applist_new.hex(),
                   "purpose": "call cfw_applist_show instead of AppListView::show (launcher home hidden while a phone is linked)"},
                  {"site": hex(BOARD_SITE), "len": 4, "old": board_stock.hex(), "new": board_new.hex(),
                   "purpose": "call cfw_board_show instead of BoardView::show (launcher board hidden while a phone is linked)"},
                  *lcdc_hooks],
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
