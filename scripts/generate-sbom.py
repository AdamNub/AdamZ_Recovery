#!/usr/bin/env python3
"""Generate a deterministic JSON Software Bill of Materials (SBOM-lite) for Adamz Recovery.

Scans manifests/source-lock.json and platform/adamz/ modules/Android.bp files
using Python stdlib only. Does not assert legal compliance or re-license any
upstream component.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def git_head(repo: Path) -> str:
    try:
        return subprocess.check_output(["git", "-C", str(repo), "rev-parse", "HEAD"], text=True).strip()
    except (subprocess.SubprocessError, OSError):
        return "unknown"


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    h.update(path.read_bytes())
    return h.hexdigest()


def discover_soong_modules(platform_dir: Path) -> list[dict[str, str]]:
    modules: list[dict[str, str]] = []
    for bp in sorted(platform_dir.rglob("Android.bp")):
        text = bp.read_text(encoding="utf-8", errors="replace")
        rel = bp.relative_to(ROOT).as_posix()
        for m in re.finditer(r"\b(cc_library_static|cc_library_shared|cc_library|cc_binary|cc_test)\s*\{[^}]*?\bname\s*:\s*\"([^\"]+)\"", text, re.S):
            modules.append({
                "name": m.group(2),
                "type": m.group(1),
                "declared_in": rel,
                "license": "original-adamz-pending-final-apache-2.0-review",
            })
    return sorted(modules, key=lambda item: (item["name"], item["declared_in"]))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", required=True, type=Path, help="Output JSON SBOM path")
    args = parser.parse_args()

    lock_path = ROOT / "manifests/source-lock.json"
    lock_data = json.loads(lock_path.read_text(encoding="utf-8"))

    upstream_components = []
    for item in lock_data.get("pinned_projects", []):
        upstream_components.append({
            "name": item.get("name"),
            "owner": item.get("remote"),
            "path": item.get("path"),
            "revision": item.get("revision"),
            "license": "upstream-preserved-see-source-repo",
            "redistributed_in_this_repo": False,
        })

    modules = discover_soong_modules(ROOT / "platform/adamz")
    patch_files = sorted((ROOT / "ui/adamz/patches").glob("*.patch"))
    patches = [
        {
            "path": p.relative_to(ROOT).as_posix(),
            "sha256": sha256_file(p),
            "license": "derived-patch-respects-upstream-twrp-license",
        }
        for p in patch_files
    ]

    sbom = {
        "sbom_format": "adamz-sbom-lite-v1",
        "project": "AdamZ_Recovery",
        "git_commit": git_head(ROOT),
        "license_notice": "Original Adamz code license finalization pending; all upstream/third-party licenses preserved. See NOTICE and docs/licensing-and-attribution.md.",
        "release_lock_complete": lock_data.get("release_lock_complete"),
        "counts": {
            "upstream_pinned_projects": len(upstream_components),
            "adamz_soong_modules": len(modules),
            "twrp_patches": len(patches),
        },
        "upstream_manifest": lock_data.get("upstream_manifest", {}),
        "upstream_components": upstream_components,
        "adamz_soong_modules": modules,
        "ui_patches": patches,
    }

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(sbom, indent=2) + "\n", encoding="utf-8")
    print(
        f"[sbom] upstream={len(upstream_components)} soong_modules={len(modules)} "
        f"patches={len(patches)} -> {args.out}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
