from pathlib import Path
import re
import unittest


ROOT = Path(__file__).resolve().parents[1]
CHANGELOGS = ROOT / "changelogs"

# NIMO and MemoMind take the revision at build time. Their hardware test plans
# and image pins record the revision that went into each build.
REVISION_SOURCES = {
    "aizo-tm21": ("build.py", r"REVISION = (\d+)"),
    "even-g1": ("cfw/src/g1cfw.c", r"#define\s+CFW_PROTOCOL\s+(\d+)"),
    "even-g2": ("patches/settings_ext.c", r'"GLASSLYCFW/(\d+)"'),
    "halliday-g2": ("module/glassly.c", r'"glassly",\s*"(\d+)"'),
    "memomind-one": ("analysis/*/pins.json", r'"GLASSLYCFW/(\d+)"'),
    "nimo": ("tests/hardware/steps-*.json", r'"GLASSLYCFW/(\d+)"'),
    "rayneo-io": ("patches/cfw.h", r'"GLASSLYCFW-IO/(\d+)"'),
}

IMAGE = r"!\[[^\]\n]+\]\((images/[\w.-]+)\)"
SECTION = rf"(?:- .+\n(?:  {IMAGE}(?: {IMAGE})*\n)?)+"


class ChangelogTests(unittest.TestCase):
    def test_current_revisions_have_notes(self):
        for device, (pattern, version) in REVISION_SOURCES.items():
            with self.subTest(device=device):
                revisions = [
                    int(number)
                    for path in (ROOT / "projects" / device).glob(pattern)
                    for number in re.findall(version, path.read_text(encoding="utf-8"))
                ]
                self.assertTrue(revisions, f"Cannot find the {device} revision in {pattern}")
                note = CHANGELOGS / device / f"{max(revisions)}.md"
                self.assertTrue(note.is_file(), f"Add the firmware changelog at {note}")

    def test_notes_are_indexed_and_use_app_sections(self):
        index = (CHANGELOGS / "README.md").read_text(encoding="utf-8")
        notes = sorted(CHANGELOGS.glob("*/*.md"))
        links = re.findall(r"\]\(([\w-]+/\d+\.md)\)", index)
        self.assertCountEqual(links, [note.relative_to(CHANGELOGS).as_posix() for note in notes])
        for note in notes:
            with self.subTest(note=note):
                text = note.read_text(encoding="utf-8")
                self.assertRegex(
                    text,
                    rf"\A## What's new\n\n{SECTION}\n## Under the hood\n\n{SECTION}\Z",
                )
                for image in re.findall(IMAGE, text):
                    self.assertTrue((note.parent / image).is_file(), f"Add the screenshot {image}")
