"""Repack the pinned Halliday 1.2.0 APK splits with a single-attempt local OTA path."""

import argparse
import copy
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import zipfile


LIBRARY = "lib/arm64-v8a/libapp.so"
LIBRARY_SHA256 = "f04b54da17093fee992bf22c867f5b3d66a6e27ad815d1b7b86d463424bf4cc9"
APK_HASHES = {
    "base.apk": "d16e5b905ad0c96876cbe5b8d6f864d3692845b010fd9e3d6a4f3e04d80aea5f",
    "split_config.arm64_v8a.apk": "ae4194a20bb62c7fa8cc42a98179b308a3d2274de4119deb7500909c6d720081",
    "split_config.xxhdpi.apk": "5aa7f494e28543796ea0fa62b51e93b153c63455f15016e12040c2e949aee5ff",
}


def branch(pc, target, link=False):
    delta = target - pc
    if delta % 4 or not -(1 << 27) <= delta < (1 << 27):
        raise ValueError("ARM64 branch target is out of range.")
    return struct.pack("<I", (0x94000000 if link else 0x14000000) | ((delta // 4) & 0x3FFFFFF))


def words(*values):
    return struct.pack("<" + "I" * len(values), *values)


PATCHES = (
    (
        "device_settings_opens_local_ota",
        0xAFD2E4,
        bytes.fromhex("70234091106e45f9"),
        words(0x91409F70, 0xF944E210),
    ),
    (
        "only_firmware_a_required",
        0x9AF100,
        bytes.fromhex("01b043b821801c8b3f00166ba1010054"),
        branch(0x9AF100, 0x9AF140) + words(0xF9404B64)
        + branch(0x9AF108, 0x9AFEAC) + words(0xD503201F),
    ),
    (
        "always_select_firmware_a",
        0x9C3270,
        bytes.fromhex("0102919a"),
        words(0x910082C1),
    ),
    (
        "stop_after_success",
        0x9B3EBC,
        bytes.fromhex("4aedff97"),
        branch(0x9B3EBC, 0x9AF104, link=True),
    ),
    (
        "stop_after_recording_failure",
        0x9C4988,
        bytes.fromhex("66070094a3035cf8"),
        branch(0x9C4988, 0x9AF104, link=True) + branch(0x9C498C, 0x9C4AA0),
    ),
)


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def file_offset(data, address, length):
    if data[:6] != b"\x7fELF\x02\x01" or struct.unpack_from("<H", data, 18)[0] != 183:
        raise ValueError("Expected a little-endian ARM64 ELF library.")
    table = struct.unpack_from("<Q", data, 32)[0]
    stride, count = struct.unpack_from("<HH", data, 54)
    for index in range(count):
        kind, flags, offset, virtual, _, size = struct.unpack_from("<IIQQQQ", data, table + index * stride)
        if kind == 1 and flags & 1 and virtual <= address and address + length <= virtual + size:
            return offset + address - virtual
    raise ValueError(f"Patch address {address:#x} is outside executable file-backed segments.")


def patch_library(data):
    if sha256(data) != LIBRARY_SHA256:
        raise ValueError("Unexpected libapp.so. Use the captured Halliday 1.2.0 build 200 ARM64 split.")
    patched = bytearray(data)
    records = []
    for name, address, before, after in PATCHES:
        offset = file_offset(data, address, len(before))
        if len(before) != len(after) or data[offset:offset + len(before)] != before:
            raise ValueError(f"Original instructions differ at {name} ({address:#x}).")
        patched[offset:offset + len(before)] = after
        records.append({"name": name, "virtual_address": hex(address), "file_offset": hex(offset),
                        "before": before.hex(), "after": after.hex()})
    return bytes(patched), records


def unsigned_split(source, destination, library=None):
    with zipfile.ZipFile(source) as src, zipfile.ZipFile(destination, "w") as dst:
        if len(src.namelist()) != len(set(src.namelist())):
            raise ValueError("APK contains duplicate ZIP entries.")
        for entry in src.infolist():
            name = entry.filename.upper()
            if name == "STAMP-CERT-SHA256" or (name.startswith("META-INF/") and name.endswith((".RSA", ".DSA", ".EC", ".SF", "MANIFEST.MF"))):
                continue
            data = library if entry.filename == LIBRARY and library is not None else src.read(entry)
            dst.writestr(copy.copy(entry), data)


def verify_contents(source, output, library=None):
    with zipfile.ZipFile(source) as src, zipfile.ZipFile(output) as dst:
        for name in src.namelist():
            upper = name.upper()
            if upper == "STAMP-CERT-SHA256" or (upper.startswith("META-INF/") and upper.endswith((".RSA", ".DSA", ".EC", ".SF", "MANIFEST.MF"))):
                continue
            expected = library if name == LIBRARY and library is not None else src.read(name)
            if dst.read(name) != expected:
                raise ValueError(f"Rebuilt APK changed an unexpected entry: {name}")


def build(args):
    inputs = [args.apk_dir / name for name in APK_HASHES]
    for source in inputs:
        if sha256(source.read_bytes()) != APK_HASHES[source.name]:
            raise ValueError(f"Unexpected {source.name}. Use the captured Halliday 1.2.0 build 200 APK set.")
    with zipfile.ZipFile(inputs[1]) as apk:
        library, records = patch_library(apk.read(LIBRARY))
    if args.output.exists():
        raise ValueError("Output already exists. Choose a fresh directory.")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="halliday-apk-", dir=args.output.parent) as temp:
        folder = Path(temp)
        publication = folder / "result"
        publication.mkdir()
        manifest = {"input_libapp_sha256": LIBRARY_SHA256, "output_libapp_sha256": sha256(library),
                    "patches": records, "hardware_verified": False, "apks": []}
        for source in inputs:
            replacement = library if source == inputs[1] else None
            unsigned, aligned = folder / "unsigned.apk", folder / "aligned.apk"
            unsigned_split(source, unsigned, replacement)
            subprocess.run([str(args.build_tools / "zipalign"), "-f", "-P", "16", "4", str(unsigned), str(aligned)], check=True)
            target = publication / source.name
            subprocess.run([str(args.build_tools / "apksigner"), "sign", "--ks", str(args.keystore.resolve()),
                            "--ks-key-alias", args.alias, "--ks-pass", "file:" + str(args.password_file.resolve()),
                            "--v4-signing-enabled", "false", "--out", str(target), str(aligned)], check=True)
            subprocess.run([str(args.build_tools / "apksigner"), "verify", "--verbose", str(target)], check=True)
            subprocess.run([str(args.build_tools / "zipalign"), "-c", "-P", "16", "4", str(target)], check=True)
            verify_contents(source, target, replacement)
            manifest["apks"].append({"name": source.name, "input_sha256": sha256(source.read_bytes()),
                                     "output_sha256": sha256(target.read_bytes()), "bytes": target.stat().st_size})
        (publication / "patch-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
        publication.rename(args.output)
    return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("apk_dir", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("keystore", type=Path)
    parser.add_argument("password_file", type=Path)
    parser.add_argument("--alias", default="glassly-development")
    parser.add_argument("--build-tools", type=Path, required=True)
    args = parser.parse_args()
    try:
        manifest = build(args)
    except (OSError, ValueError, zipfile.BadZipFile, subprocess.CalledProcessError) as error:
        parser.exit(1, f"Development APK build failed: {error}\n")
    print(json.dumps(manifest, indent=2))


if __name__ == "__main__":
    main()
