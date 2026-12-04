"""Build the build 2279 label experiment with development or preserved vendor metadata."""

import argparse
from copy import copy
import hashlib
from io import BytesIO
import os
from pathlib import Path
import subprocess
import struct
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from patch_about_label import NEW_LABEL, OFFSET, OLD_LABEL
from patch_versions import bump_versions

OTA_SHA256 = "c256001627be789a2ccff9e9665df9cee4cbec0733c08df4d879747fe0632e2a"
AP = "nuttx_ap.bin"


def apk_signing_block(data):
    with ZipFile(BytesIO(data)) as archive:
        central_directory = archive.start_dir
    if data[central_directory - 16:central_directory] != b"APK Sig Block 42":
        raise ValueError("Expected the captured vendor APK signing block before the central directory.")
    size = struct.unpack_from("<Q", data, central_directory - 24)[0]
    start = central_directory - size - 8
    if start < 0 or struct.unpack_from("<Q", data, start)[0] != size:
        raise ValueError("Vendor APK signing block has inconsistent lengths.")
    return data[start:central_directory]


def preserve_signing_block(archive, stock_zip):
    block = apk_signing_block(stock_zip)
    data = bytearray(archive.read_bytes())
    with ZipFile(BytesIO(data)) as rebuilt:
        central_directory = rebuilt.start_dir
        end_record = len(data) - len(rebuilt.comment) - 22
    if data[end_record:end_record + 4] != b"PK\x05\x06":
        raise ValueError("Rebuilt ZIP end record is invalid.")
    struct.pack_into("<I", data, end_record + 16, central_directory + len(block))
    archive.write_bytes(data[:central_directory] + block + data[central_directory:])
    if apk_signing_block(archive.read_bytes()) != block:
        raise ValueError("Vendor APK signing block was not preserved exactly.")


def build(stock_file, candidate_file, output, keystore, alias, password_file, *,
          preserve_vendor_meta_inf=False, bump_version=False):
    stock_zip = stock_file.read_bytes()
    if hashlib.sha256(stock_zip).hexdigest() != OTA_SHA256:
        raise ValueError("Select the captured build 2279 OTA archive.")
    candidate = candidate_file.read_bytes()
    with ZipFile(BytesIO(stock_zip)) as stock:
        original = stock.read(AP)
        end = OFFSET + len(OLD_LABEL)
        if original[OFFSET:end + 1] != OLD_LABEL + b"\0" or candidate != original[:OFFSET] + NEW_LABEL + original[end:]:
            raise ValueError("Select the build 2279 AP image containing only the About-label edit.")
        payloads = {name: stock.read(name) for name in stock.namelist()}
        payloads[AP] = candidate
        if bump_version:
            payloads = bump_versions(payloads)
        with TemporaryDirectory(dir=output.parent) as directory:
            archive = Path(directory) / "development.zip"
            members = [entry for entry in stock.infolist()
                       if preserve_vendor_meta_inf or not entry.filename.startswith("META-INF/")]
            with ZipFile(archive, "x") as unsigned:
                unsigned.comment = stock.comment
                for entry in members:
                    data = payloads[entry.filename]
                    unsigned.writestr(copy(entry), data)
            if preserve_vendor_meta_inf:
                preserve_signing_block(archive, stock_zip)
            else:
                credentials = ["-keystore", str(keystore), "-storepass:file", str(password_file)]
                subprocess.run(["jarsigner", *credentials, "-digestalg", "SHA-256", "-sigalg", "SHA256withRSA",
                                "-sigfile", "GLASSLY", str(archive), alias], check=True)
                subprocess.run(["jarsigner", "-verify", "-strict", *credentials, str(archive), alias], check=True)
            with ZipFile(archive) as signed:
                payload = [name for name in signed.namelist()
                           if preserve_vendor_meta_inf or not name.startswith("META-INF/")]
                if signed.testzip() is not None:
                    raise ValueError("Output ZIP failed its member CRC check.")
                if sorted(payload) != sorted(entry.filename for entry in members):
                    raise ValueError("Unexpected signed payload inventory.")
                for name in payload:
                    expected = payloads[name]
                    if signed.read(name) != expected:
                        raise ValueError(f"Unexpected signed contents in {name}.")
            os.link(archive, output)
    print(f"{hashlib.sha256(output.read_bytes()).hexdigest()}  {output}")
    if preserve_vendor_meta_inf:
        print("Vendor META-INF and APK signing block preserved byte-for-byte; signatures do not validate the edited firmware.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("stock", "candidate", "output"):
        parser.add_argument(arg, type=Path)
    for arg in ("keystore", "password_file"):
        parser.add_argument(arg, type=Path, nargs="?")
    parser.add_argument("--preserve-vendor-meta-inf", action="store_true",
                        help="Keep vendor META-INF and APK signing block; edited firmware will not match the signed digests.")
    parser.add_argument("--bump-version", action="store_true",
                        help="Set build 2280 and version 1.2.1.202611240200 in the pinned firmware images.")
    parser.add_argument("--alias", default="glassly-development")
    args = parser.parse_args()
    if args.preserve_vendor_meta_inf and (args.keystore or args.password_file):
        parser.error("Omit signing credentials when preserving vendor META-INF.")
    if not args.preserve_vendor_meta_inf and (not args.keystore or not args.password_file):
        parser.error("Supply keystore and password_file, or use --preserve-vendor-meta-inf.")
    try:
        build(args.stock, args.candidate, args.output, args.keystore, args.alias, args.password_file,
              preserve_vendor_meta_inf=args.preserve_vendor_meta_inf, bump_version=args.bump_version)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
