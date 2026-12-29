#!/usr/bin/env python3
"""Capture and verify exact revisions in a synchronized Android Repo workspace."""
import argparse, json, os, re, subprocess
import xml.etree.ElementTree as ET
from pathlib import Path

SHA = re.compile(r"^[0-9a-f]{40}$")

def fail(message):
    raise SystemExit("ERROR: " + message)

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("workspace", type=Path)
    workspace = parser.parse_args().workspace.resolve()
    repo_dir = workspace / ".repo"
    stamp = workspace / ".adamz-platform-source-revision"
    if not repo_dir.is_dir():
        fail("not a Repo workspace: " + str(workspace))
    if not stamp.is_file():
        fail("Adamz platform revision stamp is missing")
    platform_revision = stamp.read_text(encoding="utf-8").strip()
    if not SHA.fullmatch(platform_revision):
        fail("Adamz platform revision is not a full commit SHA")
    resolved = repo_dir / "adamz-resolved-manifest.xml"
    lock_path = repo_dir / "adamz-source-lock.json"
    resolved_tmp = repo_dir / "adamz-resolved-manifest.xml.tmp"
    lock_tmp = repo_dir / "adamz-source-lock.json.tmp"
    if any(path.exists() for path in (resolved, lock_path, resolved_tmp, lock_tmp)):
        fail("resolved source snapshot or interrupted temporary output already exists; refusing to overwrite")
    result = subprocess.run(
        ["repo", "manifest", "-r", "-o", str(resolved_tmp)], cwd=workspace,
        text=True, capture_output=True, check=False, timeout=180)
    if result.returncode:
        fail("repo manifest -r failed: " + (result.stderr.strip() or result.stdout.strip()))
    if not resolved_tmp.is_file():
        fail("repo manifest did not create the resolved manifest")
    try:
        root = ET.parse(resolved_tmp).getroot()
    except (ET.ParseError, OSError) as exc:
        fail("cannot parse resolved manifest: " + str(exc))
    if root.tag != "manifest":
        fail("resolved manifest root must be manifest")
    projects, seen = [], set()
    for node in root.findall("project"):
        name, path, revision = node.get("name"), node.get("path"), node.get("revision")
        path = path or name
        if not name or not path or not revision:
            fail("resolved project missing name/path/revision")
        if not SHA.fullmatch(revision):
            fail(name + ": revision is not an immutable 40-character SHA: " + revision)
        rel = Path(path)
        if rel.is_absolute() or ".." in rel.parts or path in seen:
            fail(name + ": unsafe or duplicate project path " + path)
        seen.add(path)
        head = subprocess.run(["git", "-C", str(workspace / rel), "rev-parse", "HEAD"],
                              text=True, capture_output=True, check=False, timeout=30)
        if head.returncode:
            fail(name + ": checkout is not a readable Git project at " + path)
        actual = head.stdout.strip()
        if actual != revision:
            fail(name + ": checkout HEAD does not match resolved manifest revision")
        projects.append({"name": name, "path": path, "remote": node.get("remote", ""),
                         "revision": revision, "groups": node.get("groups", "")})
    if not projects:
        fail("resolved manifest contains no projects")
    lock = {
        "schema_version": 1, "project": "Adamz Recovery",
        "status": "resolved-workspace-snapshot-not-release-approved",
        "release_approved": False,
        "upstream_manifest_commit": "6dc117d9cbd08430daa16db2013560e1c4017fa8",
        "adamz_platform_revision": platform_revision,
        "project_count": len(projects), "projects": projects,
        "validation": {"repo_manifest_resolved": True,
                       "every_project_revision_is_immutable_sha": True,
                       "every_checkout_head_matches_manifest": True,
                       "android_soong_build": False, "recovery_image_build": False,
                       "device_boot": False},
        "notice": "Reproducible checkout snapshot only; not a reviewed release lock or support declaration."
    }
    lock_tmp.write_text(json.dumps(lock, indent=2) + "\n", encoding="utf-8")
    try:
        # Publish only after both temporary files are complete. Each rename is
        # atomic on this filesystem; roll back if publishing the pair fails.
        os.replace(resolved_tmp, resolved)
        os.replace(lock_tmp, lock_path)
    except OSError as exc:
        resolved.unlink(missing_ok=True)
        lock_path.unlink(missing_ok=True)
        fail("could not publish complete source snapshot: " + str(exc))
    finally:
        resolved_tmp.unlink(missing_ok=True)
        lock_tmp.unlink(missing_ok=True)
    print("Resolved source snapshot: PASS (" + str(len(projects)) + " projects)")
    print("Manifest: " + str(resolved))
    print("Lock: " + str(lock_path))
    print("Release approval remains false pending source, licensing, build, and device reviews.")

if __name__ == "__main__":
    main()
