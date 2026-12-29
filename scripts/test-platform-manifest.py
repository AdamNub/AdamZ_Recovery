#!/usr/bin/env python3
"""Structural validation for the universal, device-independent platform lock."""
import json
import re
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SHA = re.compile(r"^[0-9a-f]{40}$")
EXPECTED_MANIFEST_COMMIT = "6dc117d9cbd08430daa16db2013560e1c4017fa8"


def fail(message: str) -> None:
    raise SystemExit("ERROR: " + message)


def main() -> None:
    try:
        manifest = ET.parse(ROOT / "manifests/adamz-platform.xml").getroot()
        lock = json.loads((ROOT / "manifests/platform-source-lock.json").read_text())
    except (ET.ParseError, OSError, json.JSONDecodeError) as exc:
        fail(f"cannot parse universal manifest or lock: {exc}")

    if manifest.tag != "manifest":
        fail("universal overlay root must be <manifest>")
    if manifest.findall("project") or manifest.findall("extend-project"):
        fail("static universal overlay must not duplicate generated lock entries")

    upstream = lock.get("upstream_manifest", {})
    if upstream.get("commit") != EXPECTED_MANIFEST_COMMIT:
        fail("universal source lock uses an unexpected upstream manifest commit")
    if lock.get("profile") != "universal-platform":
        fail("source lock profile must be universal-platform")
    if lock.get("release_lock_complete") is not False:
        fail("source lock must remain unapproved until release review")

    projects = lock.get("projects")
    if not isinstance(projects, list) or len(projects) < 2:
        fail("universal source lock must contain at least the two required TWRP projects")
    if lock.get("project_count") != len(projects):
        fail("project_count does not match the projects array")

    names, paths, revisions = set(), set(), {}
    for item in projects:
        name, path, revision = (item.get(key) for key in ("name", "path", "revision"))
        if not all(isinstance(value, str) and value for value in (name, path, revision)):
            fail("universal project is missing name, path, or revision")
        if not SHA.fullmatch(revision):
            fail(f"{name}: revision must be a full immutable SHA")
        normalized = Path(path)
        if normalized.is_absolute() or ".." in normalized.parts:
            fail(f"{name}: unsafe project path {path}")
        if name in names or path in paths:
            fail(f"duplicate universal project name or path: {name} / {path}")
        if path.startswith("reference/"):
            fail(f"reference-only project leaked into universal lock: {path}")
        if path.startswith("device/realme/nashc") or path.startswith("kernel/realme/nashc"):
            fail(f"nashc-specific device/kernel project leaked into universal lock: {path}")
        names.add(name)
        paths.add(path)
        revisions[name] = revision

    expected = {
        "android_bootable_recovery": "5c3d206a5eeb3d446bcda8248a405a4b278bab5c",
        "android_vendor_twrp": "664ac3aa7a569d28d902734c741a629a59bab32d",
    }
    for name, revision in expected.items():
        if revisions.get(name) != revision:
            fail(f"{name}: expected reviewed revision {revision}")

    excluded = lock.get("excluded_reference_projects", [])
    excluded_paths = lock.get("excluded_reference_paths", [])
    for item in excluded:
        path = item.get("path", "")
        if not path.startswith("reference/"):
            fail(f"excluded project is not reference-only: {path}")
    if any(not path.startswith("reference/") for path in excluded_paths):
        fail("excluded_reference_paths contains a non-reference path")

    generator = ROOT / "scripts/generate-platform-lock-manifest.py"
    with tempfile.TemporaryDirectory(prefix="adamz-platform-lock-") as temp:
        output = Path(temp) / "generated.xml"
        subprocess.run(
            [sys.executable, str(generator),
             str(ROOT / "manifests/platform-source-lock.json"), str(output)],
            check=True,
        )
        generated = ET.parse(output).getroot()
        entries = generated.findall("extend-project")
        if len(entries) != len(projects):
            fail("generated Repo overlay does not contain every locked project")
        generated_by_name = {node.get("name"): node for node in entries}
        for item in projects:
            node = generated_by_name.get(item["name"])
            if node is None or node.get("revision") != item["revision"] or \
               node.get("path") != item["path"]:
                fail(f"generated Repo overlay differs from lock for {item['name']}")

    print(
        "Universal platform manifest validation: PASS "
        f"({len(projects)} immutable project pins; no nashc device/kernel imports)"
    )


if __name__ == "__main__":
    main()
