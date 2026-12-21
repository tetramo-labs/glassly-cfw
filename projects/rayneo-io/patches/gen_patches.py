#!/usr/bin/env python3
"""
Generate the committed Glassly CFW patch sets from the stock RayNeo iO
`nuttx_ap.bin` images in bases.py. This is the clang half of the build: it resolves
and verifies every firmware address, compiles the injected C module (build.py ->
clang), lays it out, and writes the offset/old/new patch list plus base and
output SHA-256s.

The resulting JSON is committed and is the source of truth; apply_patches.py
replays it with no compiler at all, so the exact reviewed firmware can be rebuilt
on any machine. A different clang version may produce different bytes — that is
why the JSON, not the compiler, is the committed artifact.

Usage:
  gen_patches.py              # every base, from the cached OTA archives -> patches/
  gen_patches.py <out_dir>    # every base, patch and hook lists into another directory
"""
import sys, os, json, hashlib, re

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import build  # noqa: E402
from apply_patches import ApplyError, stock_ap_from_cache  # noqa: E402
from bases import BASES  # noqa: E402


def write_json(path, value):
    with open(path, "w") as f:
        json.dump(value, f, indent=2)
        f.write("\n")


def generate(base, out_dir):
    stock = stock_ap_from_cache(base)
    patched, ops, info = build.build_ap(stock)
    spec = {
        "base": "nuttx_ap.bin",
        "base_version": base.version,
        "base_sha256": hashlib.sha256(stock).hexdigest(),
        "output_sha256": hashlib.sha256(patched).hexdigest(),
        "module_va": hex(info["module_va"]),
        "module_bytes": info["blob_len"],
        "patches": ops,
    }
    write_json(os.path.join(out_dir, base.patches), spec)
    with open(os.path.join(HERE, "cfw.h")) as f:
        revision = re.search(r'^#define REV_STRING "([^"]+)"', f.read(), re.MULTILINE).group(1)
    write_json(os.path.join(out_dir, base.hooks), {
        "base": f"nuttx_ap.bin (Strix OS {base.version})",
        "revision": revision,
        "ap_load_base": hex(build.BASE),
        "partition_capacity": hex(build.CAPACITY),
        "size_ceiling_bytes": build.SIZE_LIMIT,
        "build_info_footer": build.FOOTER.hex(),
        "module_va": spec["module_va"],
        "module_bytes": spec["module_bytes"],
        "ap_sha256": spec["output_sha256"],
        "hooks": info["hooks"],
    })
    print(f"Strix OS {base.version}: {len(ops)} patches, {len(info['resolved'])} symbols verified")
    print(f"  module  {info['blob_len']} B @ {info['module_va']:#x}")
    print(f"  output  sha256 {spec['output_sha256']}")


def main(argv):
    out_dir = argv[1] if len(argv) >= 2 else HERE
    for base in BASES:
        generate(base, out_dir)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv))
    except (ApplyError, build.BuildError, ValueError) as e:
        print("FAIL:", e, file=sys.stderr)
        sys.exit(1)
