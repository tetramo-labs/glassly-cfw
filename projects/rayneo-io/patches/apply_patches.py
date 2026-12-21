#!/usr/bin/env python3
"""
Apply the committed Glassly CFW patch sets to the stock RayNeo iO `nuttx_ap.bin`
images in bases.py. This is the compiler-free half of the build: no clang,
no C sources, nothing but the Python standard library, so it runs anywhere.

The patch JSON is produced by gen_patches.py (which needs clang) and committed to
git, so the exact reviewed image can be rebuilt on any machine without
reproducing clang's byte-for-byte output.

Usage:
  apply_patches.py             # apply to every cached stock AP -> build/nuttx_ap.cfw*.bin
  apply_patches.py --verify    # apply + check hashes + idempotency round-trip, no output

The stock APs come from the cached OTA archives. The patch JSON schema:

  {"base": "nuttx_ap.bin", "base_sha256": "...", "output_sha256": "...",
   "patches": [{"offset": int, "old": "hex", "new": "hex", "desc": "..."}, ...]}

Each patch writes `new` at `offset` after checking the stock bytes there equal
`old` (a sanity + double-apply guard). A patch with empty `old` appends/extends at
the end of the file (offset must equal the current length).
"""
import sys, os, json, hashlib, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from bases import BASES  # noqa: E402

AP_MEMBER = "nuttx_ap.bin"


class ApplyError(Exception):
    pass


def _sha256(b):
    return hashlib.sha256(b).hexdigest()


def cached_archive(base):
    return os.path.join(REPO, "cache", base.archive)


def stock_ap_from_cache(base):
    path = cached_archive(base)
    if not os.path.exists(path):
        raise ApplyError(f"cached stock archive not found: {path}\n"
                         "    run ./build_cfw.sh once to download it")
    with zipfile.ZipFile(path) as z:
        return z.read(AP_MEMBER)


def apply_ops(img, ops):
    buf = bytearray(img)
    for i, op in enumerate(ops):
        off = op["offset"]
        old = bytes.fromhex(op.get("old", ""))
        new = bytes.fromhex(op["new"])
        tag = f"patch #{i} @ {off:#x}" + (f" ({op['desc']})" if op.get("desc") else "")
        if old:
            cur = bytes(buf[off:off + len(old)])
            if cur == new and cur != old:
                continue  # already applied (idempotent)
            if cur != old:
                raise ApplyError(f"{tag}: expected {old.hex()} found {cur.hex()} "
                                 "(input is not the stock base, or partially patched)")
            buf[off:off + len(new)] = new
        else:
            end = off + len(new)
            if off <= len(buf) and bytes(buf[off:end]) == new and end <= len(buf):
                continue  # already applied
            if off != len(buf):
                raise ApplyError(f"{tag}: append offset {off:#x} != length {len(buf):#x}")
            buf.extend(new)
    return bytes(buf)


def load_spec(base):
    with open(os.path.join(HERE, base.patches)) as f:
        return json.load(f)


def patched_ap_path(base):
    return os.path.join(REPO, "build", f"nuttx_ap.cfw{base.package_suffix}.bin")


def apply(base, spec):
    if spec.get("base_sha256") and _sha256(base) != spec["base_sha256"]:
        raise ApplyError(f"base image hash mismatch\n    expected {spec['base_sha256']}\n    got      {_sha256(base)}")
    out = apply_ops(base, spec["patches"])
    if spec.get("output_sha256") and _sha256(out) != spec["output_sha256"]:
        raise ApplyError(f"patched image hash mismatch\n    expected {spec['output_sha256']}\n    got      {_sha256(out)}")
    return out


def main(argv):
    verify = "--verify" in argv
    try:
        for base in BASES:
            spec = load_spec(base)
            out = apply(stock_ap_from_cache(base), spec)
            print(f"  Strix OS {base.version}: applied {len(spec['patches'])} patches, output sha256 verified")
            if verify:
                if apply_ops(out, spec["patches"]) != out:
                    raise ApplyError("idempotency round-trip failed (re-apply changed the image)")
                print(f"  idempotent re-apply reproduces the image ({len(out)} bytes)")
                continue
            path = patched_ap_path(base)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "wb") as f:
                f.write(out)
            print(f"  -> {path} ({len(out)} bytes)")
        if verify:
            print("  VERIFY OK")
        return 0
    except (ApplyError, FileNotFoundError, KeyError, zipfile.BadZipFile) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
