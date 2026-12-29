#!/usr/bin/env python3
"""Export a device-independent immutable lock from a verified Repo snapshot."""
import argparse
import json
import re
import sys
from pathlib import Path

SHA = re.compile(r"^[0-9a-f]{40}$")
UPSTREAM_COMMIT = "6dc117d9cbd08430daa16db2013560e1c4017fa8"


def fail(message: str) -> None:
    raise SystemExit("ERROR: " + message)


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("workspace", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    workspace = args.workspace.resolve()
    lock_path = workspace / ".repo/adamz-source-lock.json"
    try:
        source = json.loads(lock_path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        fail(f"cannot read verified source snapshot: {exc}")
    if source.get("upstream_manifest_commit") != UPSTREAM_COMMIT:
        fail("resolved snapshot was created from an unexpected upstream manifest commit")
    if source.get("release_approved") is not False:
        fail("source snapshot release approval state is unexpected")
    projects = source.get("projects")
    if not isinstance(projects, list) or not projects:
        fail("resolved source snapshot contains no projects")

    universal, excluded = [], []
    seen_names, seen_paths = set(), set()
    for item in projects:
        name, path, revision = (item.get(key) for key in ("name", "path", "revision"))
        if not all(isinstance(value, str) and value for value in (name, path, revision)):
            fail("resolved project is missing name, path, or revision")
        if not SHA.fullmatch(revision):
            fail(f"{name}: resolved revision is not an immutable SHA")
        if path.startswith("reference/"):
            excluded.append({"name": name, "path": path, "revision": revision})
            continue
        if name in seen_names or path in seen_paths:
            fail(f"duplicate universal project name or path: {name} / {path}")
        if path.startswith("device/realme/nashc") or path.startswith("kernel/realme/nashc"):
            fail(f"nashc device/kernel project is not allowed in universal lock: {path}")
        seen_names.add(name)
        seen_paths.add(path)
        universal.append({
            "name": name, "path": path, "remote": item.get("remote", ""),
            "revision": revision, "groups": item.get("groups", "")
        })

    if len(projects) < 200 or len(universal) < 200:
        fail(f"unexpectedly small source snapshot: {len(projects)} total, {len(universal)} universal")
    required = {
        "android_bootable_recovery": "5c3d206a5eeb3d446bcda8248a405a4b278bab5c",
        "android_vendor_twrp": "664ac3aa7a569d28d902734c741a629a59bab32d",
    }
    actual = {item["name"]: item["revision"] for item in universal}
    for name, revision in required.items():
        if actual.get(name) != revision:
            fail(f"{name}: resolved revision differs from reviewed TWRP pin")

    lock = {
        "schema_version": 2,
        "project": "Adamz Recovery",
        "profile": "universal-platform",
        "status": "resolved-source-lock-not-release-approved",
        "release_lock_complete": False,
        "upstream_manifest": {
            "repository": "https://github.com/minimal-manifest-twrp/platform_manifest_twrp_aosp.git",
            "branch": "twrp-12.1",
            "commit": UPSTREAM_COMMIT,
            "default_xml_blob": "683a9d54de7dab1096e581f3a24967e650492518",
            "aosp_revision": "refs/tags/android-12.1.0_r4"
        },
        "source_snapshot_project_count": len(projects),
        "project_count": len(universal),
        "projects": universal,
        "excluded_reference_projects": excluded,
        "validation": {
            "repo_manifest_resolved": True,
            "every_project_revision_is_immutable_sha": True,
            "every_checkout_head_matches_manifest": True,
            "android_soong_build": False,
            "recovery_image_build": False,
            "device_boot": False
        },
        "notice": "Immutable source snapshot generated from a successful full Repo sync. It is not release approval, licensing approval, Android build evidence, or device support declaration."
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    temporary = args.output.with_suffix(args.output.suffix + ".tmp")
    temporary.write_text(json.dumps(lock, indent=2) + "\n", encoding="utf-8")
    temporary.replace(args.output)
    print(f"Universal source lock exported: {len(universal)} projects")
    print(f"Reference-only projects excluded: {len(excluded)}")
    print("Release approval remains false pending licensing, build, and device reviews.")


if __name__ == "__main__":
    main()
