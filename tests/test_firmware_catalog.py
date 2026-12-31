import json
from pathlib import Path
import re
import unittest


CATALOG = Path(__file__).resolve().parents[1] / "firmware" / "catalog.json"
CHANNELS = {"dev", "beta", "production", "local"}
CONDITION = r"(?:<=|>=|!=|<|>|=)\d+(?:\.\d+)*"


class FirmwareCatalogTests(unittest.TestCase):
    """The Glassly App ignores the whole list when one entry is invalid."""

    @classmethod
    def setUpClass(cls):
        cls.catalog = json.loads(CATALOG.read_text(encoding="utf-8"))
        cls.entries = [(model, entry) for model, entries in cls.catalog["glasses"].items() for entry in entries]

    def each(self):
        for model, entry in self.entries:
            with self.subTest(model=model, name=entry.get("displayName"), version=entry.get("version")):
                yield model, entry

    def test_schema_is_the_one_apps_read(self):
        self.assertEqual(self.catalog["schema"], 1)

    def test_entries_are_complete(self):
        for model, entry in self.each():
            self.assertIn(entry["id"], ("glassly-cfw", "stock"))
            self.assertTrue(entry["displayName"] and entry["version"])
            if entry["id"] == "glassly-cfw":
                self.assertGreater(entry["revision"], 0)
                self.assertIn("file", entry)
            elif model != "Halliday G2":
                self.assertIn("file", entry)

    def test_files_are_pinned(self):
        pins = {}
        for _, entry in self.each():
            if "file" not in entry:
                continue
            file = entry["file"]
            self.assertRegex(file["name"], r"^[A-Za-z0-9][A-Za-z0-9._-]*$")
            self.assertRegex(file["sha256"], r"^[0-9a-f]{64}$")
            self.assertGreater(file["size"], 0)
            self.assertEqual(pins.setdefault(file["name"], file), file)
            if entry["id"] == "glassly-cfw":
                self.assertIn(str(entry["revision"]), re.findall(r"\d+", file["name"]))

    def test_rules_are_readable(self):
        for _, entry in self.each():
            for rule in entry.get("installsOn", []):
                self.assertRegex(rule, rf"^{CONDITION}(?: {CONDITION})*$")
            for key in ("installsOn", "channels"):
                self.assertNotEqual(entry.get(key), [])
            self.assertLessEqual(set(entry.get("channels", [])), CHANNELS)

    def test_rayneo_stock_steps_follow_the_vendor_order(self):
        steps = {
            entry["installsOn"][0]: (entry["displayName"].split(" to Glassly CFW")[0], entry["version"])
            for entry in self.catalog["glasses"]["RayNeo iO"]
            if entry["id"] == "stock" and "revision" in entry
        }
        self.assertEqual(steps, {
            "=1.0.4": ("Step 1 of 3", "1.0.7.22"),
            "=1.0.7": ("Step 2 of 3", "1.0.8.13"),
            "<1.0.7 !=1.0.4": ("Stock 1.0.4, then 3 steps", "1.0.4.12"),
        })

    def test_stock_steps_lead_to_the_offered_revision(self):
        for model, entry in self.each():
            if entry["id"] != "stock" or "revision" not in entry:
                continue
            offered = [other["revision"] for other in self.catalog["glasses"][model] if other["id"] == "glassly-cfw"]
            self.assertEqual([entry["revision"]], offered)
            self.assertTrue(entry["displayName"].endswith(f"to Glassly CFW v{entry['revision']}"))

    def test_rayneo_same_version_stock_restore(self):
        entries = self.catalog["glasses"]["RayNeo iO"]
        restores = [
            entry for entry in entries
            if entry["id"] == "stock" and ">=1.0.8 !=2.0.0" in entry["installsOn"]
        ]
        self.assertEqual(len(restores), 1)
        self.assertEqual(restores[0]["version"], "1.0.8.13")
        self.assertEqual(restores[0]["file"]["name"], "rayneo-io-stock-1.0.8.13.ota.zip")
        self.assertEqual(set(restores[0].get("channels", CHANNELS)), CHANNELS)

    def test_boot_checks_are_present(self):
        for model, entry in self.each():
            if model in ("NIMO", "MemoMind One"):
                self.assertTrue(entry["bootedVersion"])
            if model == "MemoMind One" and entry["id"] == "glassly-cfw":
                self.assertRegex(entry["bootedHeader"], r"^[0-9a-f]{64}$")

    def test_stock_is_listed_before_glassly_firmware(self):
        for model, entries in self.catalog["glasses"].items():
            with self.subTest(model=model):
                self.assertEqual(entries[0]["id"], "stock")

    def test_every_model_can_go_back_to_stock(self):
        for model, entries in self.catalog["glasses"].items():
            with self.subTest(model=model):
                self.assertIn("stock", [entry["id"] for entry in entries])


if __name__ == "__main__":
    unittest.main()
