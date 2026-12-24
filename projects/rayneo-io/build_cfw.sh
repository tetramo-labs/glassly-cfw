#!/usr/bin/env bash
#
# build_cfw.sh — one-shot build of the Glassly CFW OTA packages for RayNeo iO.
#
#   1. create a venv (./venv) and install the test/probe deps
#   2. download + verify the pinned stock OTA archives into ./cache
#   3. apply the committed patch sets (patches/cfw_patches*.json) to nuttx_ap.bin
#   4. verify the patched AP hashes
#   5. (if clang is present) regenerate the patch sets and check they still match
#      the committed ones — a reproducibility check; never required
#   6. repack the CFW and the stock OTA archives of both bases deterministically
#   7. write build/pins.json and print every pinned hash
#
# The patch sets are committed as JSON and applied with pure-stdlib Python
# (patches/apply_patches.py), so the pinned output is reproduced regardless of
# whether a clang cross-compiler is installed. Running this twice produces
# byte-identical archives (the repack is deterministic).
#
# WARNING: this only BUILDS images. Flashing custom firmware onto the glasses
# is UNVERIFIED on hardware and can brick the device — read README.md/docs/SAFETY.md.
#
# Usage:
#   ./build_cfw.sh                  # full build
#   ./build_cfw.sh --skip-venv      # don't touch the venv
#   ./build_cfw.sh --force-download # re-download the stock archives
#   ./build_cfw.sh --update-patches # regenerate & OVERWRITE patches/cfw_patches*.json (needs clang)
set -euo pipefail

# ---- pinned config ----------------------------------------------------------
# Every revision ships once per stock base (patches/bases.py): the plain package for
# the updater of Strix OS 1.0.8.13 and CFW 21, "-legacy" for 1.0.4.12, 1.0.7.22 and CFW 20 or older.
BASES="1.0.8.13 1.0.4.12"
ap_pin() {
  case "$1" in
    1.0.8.13) echo "93203b70673c4381511b36f4c5fea6a74ff5978a810ff881b328507978c4ca96" ;;
    1.0.4.12) echo "031b9673ec3da374c1bf7558eff7e3bc326eb3d816c13f49f21daa1d7f1aaefa" ;;
  esac
}
REVISION=$(sed -n 's/^#define REV_STRING "\(.*\)"/\1/p' "$(dirname "$0")/patches/cfw.h")   # pins.json: the module's IDENT name

SKIP_VENV=0; FORCE_DOWNLOAD=0; UPDATE_PATCHES=0
for arg in "$@"; do
  case "$arg" in
    --skip-venv) SKIP_VENV=1 ;;
    --force-download) FORCE_DOWNLOAD=1 ;;
    --update-patches) UPDATE_PATCHES=1 ;;
    -h|--help) awk 'NR==1{next} /^#/{sub(/^# ?/,""); print; next} {exit}' "$0"; exit 0 ;;
    *) echo "unknown option: $arg (try --help)" >&2; exit 2 ;;
  esac
done

cd "$(dirname "$0")"
say()  { printf '\033[1;34m==>\033[0m %s\n' "$*"; }
ok()   { printf '\033[1;32m  OK\033[0m %s\n' "$*"; }
warn() { printf '\033[1;33m   !\033[0m %s\n' "$*"; }
die()  { printf '\033[1;31merror:\033[0m %s\n' "$*" >&2; exit 1; }

sha256() {
  if command -v shasum >/dev/null 2>&1; then shasum -a 256 "$1" | awk '{print $1}'
  elif command -v sha256sum >/dev/null 2>&1; then sha256sum "$1" | awk '{print $1}'
  else die "no sha256 tool (need shasum or sha256sum)"; fi
}
verify() { local got; got="$(sha256 "$1")"; [ "$got" = "$2" ] || die "$3 hash mismatch
    expected $2
    got      $got"; }
download() {
  if command -v curl >/dev/null 2>&1; then curl -fL --retry 3 --progress-bar -o "$2" "$1"
  elif command -v wget >/dev/null 2>&1; then wget -O "$2" "$1"
  else die "no downloader (need curl or wget)"; fi
}
clang_ok() {
  command -v clang >/dev/null 2>&1 || return 1
  local t; t="$(mktemp -d)"; printf 'int f(int x){return x+1;}\n' > "$t/p.c"
  local rc=0
  clang --target=thumbv8m.main-none-eabi -mcpu=cortex-m33 -mthumb -ffreestanding -c "$t/p.c" -o "$t/p.o" >/dev/null 2>&1 || rc=1
  rm -rf "$t"; return $rc
}

PY=python3

# ---- 1. venv ----------------------------------------------------------------
if [ "$SKIP_VENV" -eq 1 ]; then
  say "skipping venv setup (--skip-venv)"
else
  command -v python3 >/dev/null 2>&1 || die "python3 not found"
  [ -d venv ] || { say "creating virtualenv (./venv)"; python3 -m venv venv; }
  say "installing deps (bleak, pytest)"
  ./venv/bin/python -m pip install --quiet --upgrade pip
  ./venv/bin/python -m pip install --quiet -r requirements.txt
  PY=./venv/bin/python
  ok "venv ready — run tests with: $PY -m pytest tools/"
fi

mkdir -p cache build

base_field() { "$PY" -c 'import sys; sys.path.insert(0, "patches"); from bases import BASES
print(getattr(next(b for b in BASES if b.version == sys.argv[1]), sys.argv[2]))' "$1" "$2"; }

# ---- 2. download + verify the stock archives ---------------------------------
for base in $BASES; do
  zip="cache/$(base_field "$base" archive)"; want="$(base_field "$base" archive_sha256)"
  if [ "$FORCE_DOWNLOAD" -eq 0 ] && [ -f "$zip" ] && [ "$(sha256 "$zip")" = "$want" ]; then
    say "stock archive present ($zip)"
  else
    say "downloading the Strix OS $base payload archive"
    download "$(base_field "$base" archive_url)" "$zip"
    verify "$zip" "$want" "stock archive"
  fi
  "$PY" tools/ota_pack.py verify "$zip"     # manifest Size/Md5, AP sha
done
ok "stock archives verified"

# ---- 5. optional reproducibility check with clang ---------------------------
if [ "$UPDATE_PATCHES" -eq 1 ]; then
  clang_ok || die "--update-patches needs a working clang thumbv8m cross-compiler"
  say "regenerating the committed patch sets with clang"
  "$PY" patches/gen_patches.py
  ok "patch sets regenerated — review & commit patches/cfw_patches*.json"
elif clang_ok; then
  say "clang present — regenerating to a temp folder to check reproducibility"
  TMP="$(mktemp -d)"
  if "$PY" patches/gen_patches.py "$TMP" >/dev/null 2>&1; then
    for base in $BASES; do
      json="$(base_field "$base" patches)"
      if diff -q "patches/$json" "$TMP/$json" >/dev/null 2>&1; then ok "clang reproduces $json exactly"
      else warn "clang output differs (likely a clang-version difference) — using the committed $json"; fi
    done
  else warn "clang regeneration failed — using the committed patch sets"; fi
  rm -rf "$TMP"
else
  warn "no clang cross-compiler — skipping regeneration (the committed patch sets are applied as-is)"
fi

# ---- 3/4. apply the committed patch sets + verify the patched APs ------------
say "applying the committed patch sets"
"$PY" patches/apply_patches.py          # extracts the stock APs from the cached archives
for base in $BASES; do
  verify "build/nuttx_ap.cfw$(base_field "$base" package_suffix).bin" "$(ap_pin "$base")" "patched $base AP"
done
ok "patched APs verified"

# ---- 6. repack the OTA archives deterministically ---------------------------
for base in $BASES; do
  suffix="$(base_field "$base" package_suffix)"; zip="cache/$(base_field "$base" archive)"
  say "repacking the OTA archives for the Strix OS $base updater"
  "$PY" tools/ota_pack.py repack-cfw "$zip" "build/nuttx_ap.cfw$suffix.bin" "build/rayneo-io-glassly-cfw-${REVISION##*/}$suffix.ota.zip"
  "$PY" tools/ota_pack.py repack-stock "$zip" "build/rayneo-io-stock-$base.ota.zip"
done

# ---- 7. pins.json -----------------------------------------------------------
say "writing build/pins.json"
"$PY" - "$REVISION" <<'PYEOF'
import sys, json, hashlib
sys.path.insert(0, "patches")
from bases import BASES
revision = sys.argv[1]
def pin(path):
    data = open("build/" + path, "rb").read()
    return {"file": path, "size": len(data), "sha256": hashlib.sha256(data).hexdigest()}
pins = {"revision": revision, "packages": {}}
for base in BASES:
    ap = open(f"build/nuttx_ap.cfw{base.package_suffix}.bin", "rb").read()
    pins["packages"][base.version] = {
        "stock": pin(f"rayneo-io-stock-{base.version}.ota.zip"),
        "cfw": pin(f"rayneo-io-glassly-cfw-{revision.rpartition('/')[2]}{base.package_suffix}.ota.zip"),
        "ap_sha256": hashlib.sha256(ap).hexdigest(), "ap_md5": hashlib.md5(ap).hexdigest(),
    }
with open("build/pins.json", "w") as f:
    f.write(json.dumps(pins, indent=2) + "\n")
print(json.dumps(pins, indent=2))
PYEOF

echo
ok "done — OTA packages and pins.json in build/"
echo "    Experimental v${REVISION##*/}. Hardware validation is pending. See docs/SAFETY.md."
