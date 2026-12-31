import json
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
CHANGELOGS = ROOT / "changelogs"
OUTPUT = ROOT / "firmware" / "changelog.json"
MODELS = {
    "even-g1": "Even Realities G1",
    "even-g2": "Even Realities G2",
    "nimo": "NIMO",
    "rayneo-io": "RayNeo iO",
    "memomind-one": "MemoMind One",
    "halliday-g2": "Halliday G2",
    "aizo-tm21": "Aizo Ring",
}
TITLE = re.compile(r"^- \[v(\d+) · (.+?)\]\(([\w-]+)/\1\.md\)", re.MULTILINE)
NO_CHANGES = "No changes."


def whats_new(note):
    section = note.partition("## What's new\n")[2].partition("\n## ")[0]
    changes = [line[2:] for line in section.splitlines() if line.startswith("- ")]
    return [change for change in changes if change != NO_CHANGES]


def build():
    glasses = {model: [] for model in MODELS.values()}
    for revision, title, project in TITLE.findall((CHANGELOGS / "README.md").read_text(encoding="utf-8")):
        changes = whats_new((CHANGELOGS / project / f"{revision}.md").read_text(encoding="utf-8"))
        if changes:
            glasses[MODELS[project]].append({"revision": int(revision), "title": title, "changes": changes})
    for releases in glasses.values():
        releases.sort(key=lambda release: release["revision"], reverse=True)
    return {"schema": 1, "glasses": glasses}


def render():
    return json.dumps(build(), indent=2, ensure_ascii=False) + "\n"


if __name__ == "__main__":
    OUTPUT.write_text(render(), encoding="utf-8", newline="\n")
