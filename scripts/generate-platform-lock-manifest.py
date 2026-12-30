#!/usr/bin/env python3
"""Generate a Repo local manifest that pins every universal project to a SHA."""
import argparse
import json
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

SHA = re.compile(r"^[0-9a-f]{40}$")


def fail(message: str) -> None:
    raise SystemExit("ERROR: " + message)


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("lock", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        lock = json.loads(args.lock.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        fail(f"cannot read source lock: {exc}")
    projects = lock.get("projects")
    if not isinstance(projects, list) or not projects:
        fail("source lock has no projects array")
    root = ET.Element("manifest")
    root.append(ET.Comment(" Generated from manifests/platform-source-lock.json; do not edit. "))
    names, paths = set(), set()
    for item in projects:
        name, path, revision = (item.get(key) for key in ("name", "path", "revision"))
        if not all(isinstance(value, str) and value for value in (name, path, revision)):
            fail("project is missing name, path, or revision")
        if not SHA.fullmatch(revision):
            fail(f"{name}: revision is not a full immutable SHA")
        normalized = Path(path)
        if normalized.is_absolute() or ".." in normalized.parts:
            fail(f"{name}: unsafe project path {path}")
        if name in names or path in paths:
            fail(f"duplicate project name or path: {name} / {path}")
        if path.startswith("reference/"):
            fail(f"reference-only project leaked into universal lock: {path}")
        names.add(name)
        paths.add(path)
        tag = "project" if item.get("manifest_action") == "project" else "extend-project"
        attrs = {"name": name, "path": path, "revision": revision}
        if tag == "project":
            attrs["remote"] = item.get("remote") or "aosp"
            if item.get("groups"):
                attrs["groups"] = item["groups"]
        ET.SubElement(root, tag, attrs)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    tree = ET.ElementTree(root)
    ET.indent(tree, space="    ")
    tree.write(args.output, encoding="UTF-8", xml_declaration=True)
    print(f"Generated immutable universal Repo overlay ({len(projects)} projects): {args.output}")


if __name__ == "__main__":
    main()
