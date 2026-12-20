import hashlib

import pytest

import ota_pack

STOCK = (b'Strix OS 1.0.4\0NuttX-Strix OS 1.0.4\n\0'
         b'SW_VER="Strix OS 1.0.4"\nBUILD_VER="12"\nPRODUCT_NAME=venus_1.0\n\0FOOTER')
CFW = (b'Strix OS 2.0.0\0NuttX-Strix OS 2.0.0\n\0'
       b'SW_VER="Strix OS 2.0.0"\nBUILD_VER="0"\nPRODUCT_NAME=venus_1.0\n\0\0FOOTER')


def stock_zip(tmp_path, bth=STOCK):
    path = tmp_path / "input.zip"
    files = {"nuttx_ap.bin": STOCK, "nuttx_apc1.bin": STOCK, "nuttx_bth.bin": bth, "other": b"unchanged"}
    rows = [{"Name": name, "Size": len(data), "Md5": hashlib.md5(data).hexdigest()} for name, data in files.items()]
    files["OtaFileInfo.json"] = ota_pack.serialize_manifest(rows)
    ota_pack.write_archive(list(files), files, path)
    return path


def test_cfw_and_stock_versions(tmp_path):
    source = stock_zip(tmp_path)
    output = tmp_path / "output.zip"
    ota_pack.repack(source, output, CFW + b"module")
    order, files, rows = ota_pack.read_archive(output)
    ota_pack.verify_members(order, files, rows)
    assert files["nuttx_ap.bin"] == CFW + b"module"
    assert files["nuttx_bth.bin"] == files["nuttx_apc1.bin"] == CFW
    assert files["other"] == b"unchanged"
    ota_pack.repack(source, output)
    assert output.read_bytes() == source.read_bytes()


def test_mixed_versions_are_refused(tmp_path):
    output = tmp_path / "bad.zip"
    with pytest.raises(ota_pack.OtaError, match="wrong Strix OS"):
        ota_pack.repack(stock_zip(tmp_path), output, STOCK)
    with pytest.raises(ValueError, match="unexpected Strix OS"):
        ota_pack.repack(stock_zip(tmp_path, STOCK.replace(b'"12"', b'"13"')), output, CFW)
    assert not output.exists()
