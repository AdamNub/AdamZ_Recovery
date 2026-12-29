#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
WORKSPACE="$(mktemp -d "${TMPDIR:-/tmp}/adamz-repo-manifest.XXXXXX")"
trap 'rm -rf "$WORKSPACE"' EXIT

command -v repo >/dev/null 2>&1 || { echo "ERROR: repo launcher is required" >&2; exit 1; }
command -v git >/dev/null 2>&1 || { echo "ERROR: git is required" >&2; exit 1; }

MANIFEST_URL="https://github.com/minimal-manifest-twrp/platform_manifest_twrp_aosp.git"
MANIFEST_COMMIT="6dc117d9cbd08430daa16db2013560e1c4017fa8"

cd "$WORKSPACE"
repo init -u "$MANIFEST_URL" -b "$MANIFEST_COMMIT" --depth=1
mkdir -p .repo/local_manifests
install -m 0644 "$ROOT/manifests/adamz-platform.xml" .repo/local_manifests/adamz-platform.xml
python3 "$ROOT/scripts/generate-platform-lock-manifest.py" \
  "$ROOT/manifests/platform-source-lock.json" \
  .repo/local_manifests/adamz-platform-revisions.xml
repo manifest -o "$WORKSPACE/resolved.xml"

python3 - "$ROOT/manifests/platform-source-lock.json" "$WORKSPACE/resolved.xml" <<'PY'
import json
import sys
import xml.etree.ElementTree as ET

lock_path, manifest_path = sys.argv[1:]
lock = json.load(open(lock_path, encoding="utf-8"))
root = ET.parse(manifest_path).getroot()
resolved = {}
for project in root.findall("project"):
    name = project.get("name")
    path = project.get("path") or name
    revision = project.get("revision")
    if name in resolved:
        raise SystemExit(f"ERROR: duplicate resolved Repo project: {name}")
    resolved[name] = (path, revision)

for item in lock["projects"]:
    actual = resolved.get(item["name"])
    expected = (item["path"], item["revision"])
    if actual != expected:
        raise SystemExit(
            f"ERROR: Repo parser mismatch for {item['name']}: "
            f"expected {expected}, got {actual}"
        )

locked_names = {item["name"] for item in lock["projects"]}
for item in lock["projects"]:
    if item["name"] not in resolved:
        raise SystemExit(f"ERROR: Repo parser omitted locked project {item['name']}")

print(
    "Repo manifest parser equivalence: PASS "
    f"({len(locked_names)} locked projects resolve to the exact path and SHA)"
)
PY
