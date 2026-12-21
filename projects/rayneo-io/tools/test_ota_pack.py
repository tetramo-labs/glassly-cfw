import hashlib

import pytest

import ota_pack
from bases import CURRENT, LEGACY


def image(os_name, build, footer=b"\0FOOTER"):
    return (os_name + b"\0NuttX-" + os_name + b'\n\0SW_VER="' + os_name + b'"\n' + build
            + b"PRODUCT_NAME=venus_1.0\n" + footer)


STOCK = {base: image(base.stock_os, base.stock_build) for base in (CURRENT, LEGACY)}
CFW = {CURRENT: STOCK[CURRENT], LEGACY: image(LEGACY.cfw_os, LEGACY.cfw_build, b"\0\0FOOTER")}
WRONG = image(b"Strix OS 1.0.8", b'BUILD_VER="12"\n')
BOTH = pytest.mark.parametrize("base", (CURRENT, LEGACY), ids=("current", "legacy"))


def stock_zip(tmp_path, base, bth=None, drop=None, path=None):
    source = tmp_path / "input.zip"
    files = {"nuttx_ap.bin": STOCK[base], "nuttx_apc1.bin": STOCK[base], "nuttx_bth.bin": bth or STOCK[base]}
    if base is CURRENT:
        files["nuttx_ota.bin"] = b"recovery"
    resources = [f"nand_{i}" for i in range(base.resource_rows)]
    while len(files) + len(resources) < base.manifest_rows:
        files[f"other_{len(files)}"] = b"unchanged"
    files.update({name: name.encode() for name in resources})
    files.pop(drop, None)
    rows = [{"Name": name, "Size": len(data), "Md5": hashlib.md5(data).hexdigest(), "BurnMode": 1, "BurnPath": ""}
            for name, data in files.items()]
    root = "/mnt/nand_resource/" if base is CURRENT else ""
    for row in rows:
        if row["Name"] in resources:
            row.update(BurnMode=3, BurnPath=root + row["Name"])
    if path:
        rows[-1]["BurnPath"] = path
    files["OtaFileInfo.json"] = ota_pack.serialize_manifest(rows)
    ota_pack.write_archive(list(files), files, source)
    return source


@BOTH
def test_cfw_and_stock_versions(tmp_path, base):
    source = stock_zip(tmp_path, base)
    output = tmp_path / "output.zip"
    ota_pack.repack(source, output, CFW[base] + b"module")
    order, files, rows = ota_pack.read_archive(output)
    ota_pack.verify_members(order, files, rows)
    assert files["nuttx_ap.bin"] == CFW[base] + b"module"
    assert files["nuttx_bth.bin"] == files["nuttx_apc1.bin"] == CFW[base]
    old_order, old_files, old_rows = ota_pack.read_archive(source)
    assert order == old_order
    for row, old in zip(rows, old_rows):
        assert (row["Name"], row["BurnMode"], row["BurnPath"]) == (old["Name"], old["BurnMode"], old["BurnPath"])
        if row["Name"] not in ("nuttx_ap.bin", "nuttx_bth.bin", "nuttx_apc1.bin"):
            assert files[row["Name"]] == old_files[row["Name"]] and row == old
    ota_pack.repack(source, output)
    assert output.read_bytes() == source.read_bytes()


@BOTH
def test_mixed_versions_are_refused(tmp_path, base):
    output = tmp_path / "bad.zip"
    with pytest.raises(ota_pack.OtaError, match="wrong Strix OS"):
        ota_pack.repack(stock_zip(tmp_path, base), output, WRONG)
    with pytest.raises(ota_pack.OtaError, match="unexpected Strix OS"):
        ota_pack.repack(stock_zip(tmp_path, base, bth=WRONG), output, CFW[base])
    assert not output.exists()


def test_an_image_of_the_other_base_is_refused(tmp_path):
    for base, other in ((CURRENT, LEGACY), (LEGACY, CURRENT)):
        with pytest.raises(ota_pack.OtaError, match="wrong Strix OS"):
            ota_pack.repack(stock_zip(tmp_path, base), tmp_path / "bad.zip", CFW[other])


def test_missing_recovery_is_refused(tmp_path):
    with pytest.raises(ota_pack.OtaError, match="OTA layout"):
        ota_pack.repack(stock_zip(tmp_path, CURRENT, drop="nuttx_ota.bin"), tmp_path / "bad.zip", CFW[CURRENT])


@pytest.mark.parametrize("base, path", (
    (CURRENT, "cb_fw_venus.bin"), (LEGACY, "/mnt/nand_resource/cb_fw_venus.bin"), (LEGACY, "../cb_fw_venus.bin"),
))
def test_resource_path_of_the_other_updater_is_refused(tmp_path, base, path):
    with pytest.raises(ota_pack.OtaError, match="OTA layout"):
        ota_pack.repack(stock_zip(tmp_path, base, path=path), tmp_path / "bad.zip", CFW[base])
