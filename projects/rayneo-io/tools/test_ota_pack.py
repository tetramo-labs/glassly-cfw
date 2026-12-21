import hashlib

import pytest

import ota_pack

STOCK = (b'Strix OS 1.0.8\0NuttX-Strix OS 1.0.8\n\0'
         b'SW_VER="Strix OS 1.0.8"\nBUILD_VER="13"\nPRODUCT_NAME=venus_1.0\n\0FOOTER')


def stock_zip(tmp_path, bth=STOCK):
    path = tmp_path / "input.zip"
    files = {"nuttx_ap.bin": STOCK, "nuttx_apc1.bin": STOCK, "nuttx_bth.bin": bth, "other": b"unchanged"}
    files["nuttx_ota.bin"] = b"recovery"
    files.update({f"nand_{i}": bytes([i]) for i in range(18)})
    rows = [{"Name": name, "Size": len(data), "Md5": hashlib.md5(data).hexdigest()} for name, data in files.items()]
    ota_pack.manifest_row(rows, "nuttx_ota.bin")["BurnMode"] = 1
    for row in rows[-18:]:
        row.update(BurnMode=3, BurnPath="/mnt/nand_resource/" + row["Name"])
    files["OtaFileInfo.json"] = ota_pack.serialize_manifest(rows)
    ota_pack.write_archive(list(files), files, path)
    return path


def test_cfw_and_stock_versions(tmp_path):
    source = stock_zip(tmp_path)
    output = tmp_path / "output.zip"
    ota_pack.repack(source, output, STOCK + b"module")
    order, files, rows = ota_pack.read_archive(output)
    ota_pack.verify_members(order, files, rows)
    assert files["nuttx_ap.bin"] == STOCK + b"module"
    assert files["nuttx_bth.bin"] == files["nuttx_apc1.bin"] == STOCK
    old_order, old_files, old_rows = ota_pack.read_archive(source)
    assert order == old_order
    assert rows[1:] == old_rows[1:]
    for row in rows[1:]:
        assert files[row["Name"]] == old_files[row["Name"]]
    ota_pack.repack(source, output)
    assert output.read_bytes() == source.read_bytes()


def test_mixed_versions_are_refused(tmp_path):
    output = tmp_path / "bad.zip"
    wrong = STOCK.replace(b'"13"', b'"12"')
    with pytest.raises(ota_pack.OtaError, match="wrong Strix OS"):
        ota_pack.repack(stock_zip(tmp_path), output, wrong)
    with pytest.raises(ota_pack.OtaError, match="unexpected Strix OS"):
        ota_pack.repack(stock_zip(tmp_path, wrong), output, STOCK)
    assert not output.exists()


def test_missing_recovery_is_refused(tmp_path):
    source = stock_zip(tmp_path)
    order, members, rows = ota_pack.read_archive(source)
    order.remove("nuttx_ota.bin")
    members["OtaFileInfo.json"] = ota_pack.serialize_manifest([r for r in rows if r["Name"] != "nuttx_ota.bin"])
    ota_pack.write_archive(order, members, source)
    with pytest.raises(ota_pack.OtaError, match="OTA layout"):
        ota_pack.repack(source, tmp_path / "bad.zip", STOCK)


def test_legacy_resource_path_is_refused(tmp_path):
    source = stock_zip(tmp_path)
    order, members, rows = ota_pack.read_archive(source)
    rows[-1]["BurnPath"] = "cb_fw_venus.bin"
    members["OtaFileInfo.json"] = ota_pack.serialize_manifest(rows)
    ota_pack.write_archive(order, members, source)
    with pytest.raises(ota_pack.OtaError, match="OTA layout"):
        ota_pack.repack(source, tmp_path / "bad.zip", STOCK)
