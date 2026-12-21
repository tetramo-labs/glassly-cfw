#!/usr/bin/env python3
"""
Deterministic (un)packer for the RayNeo iO Strix OS OTA archives in bases.py.

"Deterministic" means the same inputs always produce the same output bytes on
one machine: members are deflated at zlib level 9, timestamps are fixed to the
zip epoch (1980-01-01), and external attributes are zeroed. Deflate output can
differ between zlib versions, so the pinned SHA-256s in build/pins.json are the
ones produced by `./build_cfw.sh` on the release machine; the Glassly App pins
those for both the stock and CFW archives it downloads.

Stdlib only.

Usage:
  ota_pack.py verify       <ota.zip>
  ota_pack.py repack-stock <in.zip> <out.zip>
  ota_pack.py repack-cfw   <in.zip> <patched_ap.bin> <out.zip>

`verify` checks every member against its manifest Size/Md5 and prints hashes.
`repack-stock` re-emits the archive deterministically (unchanged content).
`repack-cfw` replaces the AP, keeps the companion images on the AP's version, and
updates their manifest rows. It refuses a package its own updater would refuse.
All three print the output/AP SHA-256 and the AP MD5.
"""
import sys, os, json, hashlib, zipfile, io, struct

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "patches"))
from apply_patches import apply_ops
from bases import BASES, LEGACY
from firmware_version import has_version, version_ops

AP_NAME = "nuttx_ap.bin"
COMPANIONS = ("nuttx_bth.bin", "nuttx_apc1.bin")
MANIFEST = "OtaFileInfo.json"
ZIP_EPOCH = (1980, 1, 1, 0, 0, 0)
DEFLATE_LEVEL = 9


def _md5(b):
    return hashlib.md5(b).hexdigest()


def _sha256(b):
    return hashlib.sha256(b).hexdigest()


class OtaError(Exception):
    pass


def read_archive(path):
    """Return (order, members, manifest) where `order` is the member name list in
    archive order, `members` maps name -> bytes, and `manifest` is the parsed
    OtaFileInfo.json list."""
    order = []
    members = {}
    with zipfile.ZipFile(path) as z:
        for info in z.infolist():
            order.append(info.filename)
            members[info.filename] = z.read(info.filename)
    if MANIFEST not in members:
        raise OtaError(f"{path}: missing {MANIFEST}")
    manifest = json.loads(members[MANIFEST])
    return order, members, manifest


def manifest_row(manifest, name):
    for row in manifest:
        if row.get("Name") == name:
            return row
    raise OtaError(f"manifest has no row for {name}")


def verify_members(order, members, manifest):
    """Check each payload's bytes against its manifest Size/Md5. Raises OtaError on
    the first mismatch. OtaFileInfo.json itself has no manifest row."""
    names = [n for n in order if n != MANIFEST]
    rows = {row["Name"] for row in manifest}
    if order.count(MANIFEST) != 1 or len(names) != len(rows) or len(rows) != len(manifest) or set(names) != rows:
        raise OtaError(f"payload set {sorted(names)} != manifest set {sorted(rows)}")
    for name in names:
        row = manifest_row(manifest, name)
        b = members[name]
        if len(b) != row["Size"]:
            raise OtaError(f"{name}: size {len(b)} != manifest {row['Size']}")
        got = _md5(b)
        if got != row["Md5"]:
            raise OtaError(f"{name}: md5 {got} != manifest {row['Md5']}")


def serialize_manifest(manifest):
    """Byte image of the manifest. Matches the upstream convention used by the
    stock repack tool: UTF-8, 2-space indent, trailing newline."""
    return (json.dumps(manifest, ensure_ascii=False, indent=2) + "\n").encode("utf-8")


def write_archive(order, members, out_path):
    """Write `members` to `out_path` in `order`, deterministically: deflate level
    9, fixed epoch timestamp, zero external attributes."""
    with zipfile.ZipFile(out_path, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=DEFLATE_LEVEL) as z:
        for name in order:
            info = zipfile.ZipInfo(filename=name, date_time=ZIP_EPOCH)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0
            info.create_system = 0
            z.writestr(info, members[name], compress_type=zipfile.ZIP_DEFLATED, compresslevel=DEFLATE_LEVEL)


def source_base(members, manifest):
    base = next((b for b in BASES if has_version(members.get(AP_NAME, b""), b.stock_os, b.stock_build)), None)
    if base is None or not all(has_version(members.get(name, b""), base.stock_os, base.stock_build) for name in COMPANIONS):
        raise OtaError("unexpected Strix OS version in source archive")
    check_layout(manifest, base)
    return base


def check_layout(manifest, base):
    """The 1.0.4.12 updater takes paths relative to its resource folder and refuses
    absolute ones; the 1.0.8.13 updater takes absolute NAND paths and a recovery."""
    paths = [row.get("BurnPath", "") for row in manifest if row.get("BurnMode") == 3]
    relative = not base.resource_root
    recovery = [row.get("BurnMode") for row in manifest if row["Name"] == "nuttx_ota.bin"]
    if (len(manifest) != base.manifest_rows or len(paths) != base.resource_rows or len(set(paths)) != len(paths)
            or not all(path and path.startswith(base.resource_root) and ".." not in path for path in paths)
            or relative and any(path.startswith("/") for path in paths)
            or recovery != ([] if relative else [1])):
        raise OtaError(f"expected the {base.version} OTA layout")


def repack(in_path, out_path, patched_ap=None):
    """Build a stock archive or a CFW archive with matching Strix versions."""
    order, members, manifest = read_archive(in_path)
    verify_members(order, members, manifest)  # refuse to repack a tampered input

    if patched_ap is not None:
        base = source_base(members, manifest)
        if not has_version(patched_ap, base.cfw_os, base.cfw_build):
            raise OtaError("patched AP has the wrong Strix OS version")
        members[AP_NAME] = patched_ap
        for name in COMPANIONS:
            members[name] = apply_ops(members[name], version_ops(members[name], base))
        for name in (AP_NAME, *COMPANIONS):
            row = manifest_row(manifest, name)
            row["Size"] = len(members[name])
            row["Md5"] = _md5(members[name])
    if patched_ap is not None or members[AP_NAME].count(LEGACY.stock_os):
        # the published 1.0.4.12 stock package has a re-serialized manifest
        members[MANIFEST] = serialize_manifest(manifest)

    write_archive(order, members, out_path)

    out_bytes = open(out_path, "rb").read()
    ap = members[AP_NAME]
    return {
        "file": os.path.basename(out_path),
        "size": len(out_bytes),
        "sha256": _sha256(out_bytes),
        "ap_sha256": _sha256(ap),
        "ap_md5": _md5(ap),
    }


def main(argv):
    if len(argv) < 2:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    cmd = argv[1]
    try:
        if cmd == "verify":
            order, members, manifest = read_archive(argv[2])
            verify_members(order, members, manifest)
            ap = members[AP_NAME]
            print(f"  ok: {len(order)} members, {len(manifest)} manifest rows, all Size/Md5 verified")
            print(f"  {AP_NAME}: {len(ap)} bytes sha256 {_sha256(ap)} md5 {_md5(ap)}")
            return 0
        if cmd == "repack-stock":
            r = repack(argv[2], argv[3], patched_ap=None)
        elif cmd == "repack-cfw":
            ap = open(argv[3], "rb").read()
            r = repack(argv[2], argv[4], patched_ap=ap)
        else:
            print(f"unknown command: {cmd}", file=sys.stderr)
            return 2
    except (IndexError,) as e:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    except (OtaError, ValueError, FileNotFoundError, zipfile.BadZipFile) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    print(f"  wrote {r['file']} ({r['size']} bytes)")
    print(f"  zip  sha256 {r['sha256']}")
    print(f"  ap   sha256 {r['ap_sha256']}")
    print(f"  ap   md5    {r['ap_md5']}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
