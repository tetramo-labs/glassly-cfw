import json
from pathlib import Path
import re
import unittest

from scripts.update_compatibility import compatibility, release_files

ROOT = Path(__file__).resolve().parents[1]
NEW = "a" * 64
OLD = "b" * 64
FILES = {NEW: "g2-glassly-cfw-71.bin", OLD: "g2-glassly-cfw-70.bin"}
CATALOG = {"glasses": {"Even Realities G2": [{"file": {"sha256": NEW}}], "NIMO": []}}


def install(**changes):
    return {"model": "Even Realities G2", "sha256": NEW, "from": "2.3.0.24", "installed": 1, "failed": 0, **changes}


def rows(*installs):
    return compatibility(installs, FILES, CATALOG)["glasses"]


class CompatibilityTests(unittest.TestCase):
    def test_lists_archived_files_by_name_in_version_order(self):
        listed = rows(
            install(**{"from": "glassly-cfw"}),
            install(**{"from": "2.10.0.1"}),
            install(**{"from": "2.4.1.8", "failed": 3, "good": 2, "bad": 1}),
            install(sha256=OLD),
        )["Even Realities G2"]
        self.assertEqual(
            [(row["file"], row["from"]) for row in listed],
            [
                ("g2-glassly-cfw-70.bin", "2.3.0.24"),
                ("g2-glassly-cfw-71.bin", "2.4.1.8"),
                ("g2-glassly-cfw-71.bin", "2.10.0.1"),
                ("g2-glassly-cfw-71.bin", "glassly-cfw"),
            ],
        )
        self.assertEqual(
            listed[1],
            {
                "file": "g2-glassly-cfw-71.bin",
                "sha256": NEW,
                "from": "2.4.1.8",
                "installed": 1,
                "failed": 3,
                "good": 2,
                "bad": 1,
            },
        )
        self.assertEqual((listed[0]["good"], listed[0]["bad"]), (0, 0))

    def test_drops_reports_that_match_nothing_published(self):
        self.assertEqual(
            rows(
                install(sha256="c" * 64),
                install(model="Made up glasses"),
                install(model="NIMO"),
                install(**{"from": "<b>2.3</b>"}),
                install(installed=-1),
                install(installed=True),
                install(installed=0),
                install(good=-1),
                install(bad="1"),
            ),
            {"Even Realities G2": [], "NIMO": []},
        )

    def test_reads_sha256_digests_from_the_release(self):
        assets = [
            {"name": "a.bin", "digest": f"sha256:{NEW}"},
            {"name": "b.bin", "digest": None},
            {"name": "c.bin", "digest": "sha512:00"},
        ]
        self.assertEqual(release_files({"assets": assets}), {NEW: "a.bin"})

    def test_published_list_is_readable(self):
        published = json.loads((ROOT / "firmware" / "compatibility.json").read_text(encoding="utf-8"))
        catalog = json.loads((ROOT / "firmware" / "catalog.json").read_text(encoding="utf-8"))
        self.assertEqual(published["schema"], 1)
        self.assertLessEqual(set(published["glasses"]), set(catalog["glasses"]))
        for listed in published["glasses"].values():
            for row in listed:
                self.assertRegex(row["sha256"], re.compile(r"^[0-9a-f]{64}$"))
                self.assertGreater(row["installed"] + row["failed"], 0)


if __name__ == "__main__":
    unittest.main()
