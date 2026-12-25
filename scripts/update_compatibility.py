import argparse
import json
import os
from pathlib import Path
import re
import sys
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
CATALOG = ROOT / "firmware" / "catalog.json"
OUTPUT = ROOT / "firmware" / "compatibility.json"
INSTALLS_URL = "https://core.glasslyos.com/api/public/firmware-installs"
RELEASE_URL = "https://api.github.com/repos/tetramo-labs/glassly-cfw/releases/tags/app-assets"
FROM = re.compile(r"glassly-cfw|\d{1,12}(?:\.\d{1,12}){1,5}")


def fetch(url, token=None):
    headers = {"Accept": "application/json", "User-Agent": "glassly-cfw-compatibility"}
    if token:
        headers["Authorization"] = f"Bearer {token}"
    with urllib.request.urlopen(urllib.request.Request(url, headers=headers), timeout=30) as response:
        return json.load(response)


def release_files(release):
    files = {}
    for asset in release["assets"]:
        algorithm, _, digest = (asset.get("digest") or "").partition(":")
        if algorithm == "sha256":
            files.setdefault(digest, asset["name"])
    return files


def models_by_file(catalog):
    models = {}
    for model, entries in catalog["glasses"].items():
        for entry in entries:
            if "file" in entry:
                models.setdefault(entry["file"]["sha256"], set()).add(model)
    return models


def is_count(value):
    return type(value) is int and value >= 0


def version_key(row):
    numbers = [int(part) for part in row["from"].split(".")] if row["from"] != "glassly-cfw" else []
    return row["file"], not numbers, numbers


def compatibility(installs, files, catalog):
    owners = models_by_file(catalog)
    glasses = {model: [] for model in catalog["glasses"]}
    for install in installs:
        model, digest, source = install["model"], install["sha256"], install["from"]
        installed, failed = install["installed"], install["failed"]
        good, bad = install.get("good", 0), install.get("bad", 0)
        if model not in glasses or digest not in files or model not in owners.get(digest, {model}):
            continue
        if not FROM.fullmatch(source) or not is_count(installed) or not is_count(failed) or installed + failed == 0:
            continue
        if not is_count(good) or not is_count(bad):
            continue
        glasses[model].append(
            {
                "file": files[digest],
                "sha256": digest,
                "from": source,
                "installed": installed,
                "failed": failed,
                "good": good,
                "bad": bad,
            }
        )
    return {"schema": 1, "glasses": {model: sorted(rows, key=version_key) for model, rows in glasses.items()}}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--installs-url", default=INSTALLS_URL)
    parser.add_argument("--output", type=Path, default=OUTPUT)
    args = parser.parse_args()
    installs = fetch(args.installs_url)["installs"]
    files = release_files(fetch(RELEASE_URL, os.environ.get("GH_TOKEN")))
    catalog = json.loads(CATALOG.read_text(encoding="utf-8"))
    result = compatibility(installs, files, catalog)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8", newline="\n")
    listed = sum(len(rows) for rows in result["glasses"].values())
    print(f"Listed {listed} of {len(installs)} reported combinations")
    return 0


if __name__ == "__main__":
    sys.exit(main())
