#!/usr/bin/env python3
"""Discover and classify Soong modules across all Android.bp files."""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_SCAN_DIR = ROOT / "platform/adamz"
SKIP_DIRS = {".git", ".repo", "out"}
NAME_RE = re.compile(r'\bname\s*:\s*"([^"]+)"')
MODULE_HEADER_RE = re.compile(r"\b([A-Za-z_][A-Za-z0-9_]*)\s*$")


def strip_comments(text: str, path: Path) -> str:
    """Remove // and /* */ comments while preserving string literals and newlines."""
    out: list[str] = []
    i = 0
    n = len(text)
    in_string = False
    while i < n:
        ch = text[i]
        nxt = text[i + 1] if i + 1 < n else ""
        if in_string:
            out.append(ch)
            if ch == "\\" and i + 1 < n:
                out.append(nxt)
                i += 2
                continue
            if ch == '"':
                in_string = False
            i += 1
            continue
        if ch == '"':
            in_string = True
            out.append(ch)
            i += 1
            continue
        if ch == "/" and nxt == "/":
            i += 2
            while i < n and text[i] != "\n":
                i += 1
            continue
        if ch == "/" and nxt == "*":
            end = text.find("*/", i + 2)
            if end == -1:
                raise ValueError(f"{path}: unterminated block comment")
            out.append("\n" * text[i : end + 2].count("\n"))
            i = end + 2
            continue
        out.append(ch)
        i += 1
    if in_string:
        raise ValueError(f"{path}: unterminated string literal")
    return "".join(out)


def parse_bp_file(path: Path, base: Path) -> list[dict[str, str]]:
    """Parse top-level Soong module blocks from an Android.bp file."""
    cleaned = strip_comments(path.read_text(encoding="utf-8"), path)
    modules: list[dict[str, str]] = []
    depth = 0
    in_string = False
    block_start = -1
    block_type = ""
    i = 0
    n = len(cleaned)
    while i < n:
        ch = cleaned[i]
        if in_string:
            if ch == "\\" and i + 1 < n:
                i += 2
                continue
            if ch == '"':
                in_string = False
            i += 1
            continue
        if ch == '"':
            in_string = True
            i += 1
            continue
        if ch == "{":
            if depth == 0:
                prefix = cleaned[max(0, i - 128) : i].rstrip()
                match = MODULE_HEADER_RE.search(prefix)
                block_type = match.group(1) if match else ""
                block_start = i + 1
            depth += 1
        elif ch == "}":
            if depth == 0:
                raise ValueError(f"{path}: unexpected closing brace '}}'")
            depth -= 1
            if depth == 0 and block_type:
                body = cleaned[block_start:i]
                name_match = NAME_RE.search(body)
                if name_match:
                    modules.append(
                        {
                            "name": name_match.group(1),
                            "type": block_type,
                            "file": path.relative_to(base).as_posix(),
                        }
                    )
                block_type = ""
                block_start = -1
        i += 1
    if depth != 0:
        raise ValueError(f"{path}: unclosed brace '{{' (remaining depth={depth})")
    return modules


def classify_modules(modules: list[dict[str, str]]) -> dict[str, list[str]]:
    libraries: list[str] = []
    binaries: list[str] = []
    tests: list[str] = []
    other: list[str] = []
    for mod in modules:
        mtype = mod["type"]
        name = mod["name"]
        if mtype in {"cc_library", "cc_library_static", "cc_library_shared", "cc_library_headers"}:
            libraries.append(name)
        elif mtype == "cc_binary":
            binaries.append(name)
        elif mtype in {"cc_test", "cc_test_host"}:
            tests.append(name)
        else:
            other.append(name)
    return {
        "libraries": sorted(set(libraries)),
        "binaries": sorted(set(binaries)),
        "tests": sorted(set(tests)),
        "other": sorted(set(other)),
    }


def discover(scan_dir: Path) -> tuple[list[str], list[dict[str, str]], dict[str, list[str]]]:
    if not scan_dir.is_dir():
        raise ValueError(f"scan directory does not exist: {scan_dir}")
    bp_files = sorted(
        p
        for p in scan_dir.rglob("Android.bp")
        if p.is_file() and not any(part in SKIP_DIRS for part in p.relative_to(scan_dir).parts)
    )
    if not bp_files:
        raise ValueError(f"no Android.bp files found under {scan_dir}")

    all_modules: list[dict[str, str]] = []
    seen: dict[str, list[str]] = {}
    for bp in bp_files:
        parsed = parse_bp_file(bp, scan_dir)
        for mod in parsed:
            seen.setdefault(mod["name"], []).append(mod["file"])
            all_modules.append(mod)

    duplicates = {name: files for name, files in seen.items() if len(files) > 1}
    if duplicates:
        details = "; ".join(f"{name} ({', '.join(files)})" for name, files in sorted(duplicates.items()))
        raise ValueError(f"duplicate Soong module name(s): {details}")

    rel_files = [p.relative_to(scan_dir).as_posix() for p in bp_files]
    return rel_files, all_modules, classify_modules(all_modules)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=DEFAULT_SCAN_DIR, help="Directory to scan for Android.bp files")
    parser.add_argument(
        "--kind",
        choices=("all", "libraries", "binaries", "tests", "targets"),
        default="all",
        help="Module category to emit for --format lines",
    )
    parser.add_argument(
        "--format",
        choices=("lines", "json", "summary"),
        default="lines",
        help="Output format (default: lines)",
    )
    parser.add_argument(
        "--require",
        action="append",
        default=[],
        help="Fail if the named Soong module is not discovered (repeatable)",
    )
    args = parser.parse_args()

    try:
        bp_files, all_modules, grouped = discover(args.root.resolve())
    except (OSError, ValueError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1

    all_names = {mod["name"] for mod in all_modules}
    missing = [req for req in args.require if req not in all_names]
    if missing:
        print(
            f"ERROR: Required Soong module(s) missing under {args.root}: {', '.join(missing)}",
            file=sys.stderr,
        )
        return 1

    if args.format == "json":
        payload = {
            "root": str(args.root.resolve()),
            "android_bp_files": bp_files,
            "libraries": grouped["libraries"],
            "binaries": grouped["binaries"],
            "tests": grouped["tests"],
            "other": grouped["other"],
            "counts": {
                "android_bp_files": len(bp_files),
                "libraries": len(grouped["libraries"]),
                "binaries": len(grouped["binaries"]),
                "tests": len(grouped["tests"]),
                "other": len(grouped["other"]),
                "total": len(all_modules),
            },
            "modules": all_modules,
        }
        print(json.dumps(payload, indent=2))
        return 0

    if args.format == "summary":
        print(
            f"Discovered {len(all_modules)} Soong modules across {len(bp_files)} Android.bp file(s) "
            f"(libraries={len(grouped['libraries'])}, binaries={len(grouped['binaries'])}, tests={len(grouped['tests'])})"
        )
        for rel in bp_files:
            file_mods = [m for m in all_modules if m["file"] == rel]
            file_tests = sum(1 for m in file_mods if m["type"] in {"cc_test", "cc_test_host"})
            file_bins = sum(1 for m in file_mods if m["type"] == "cc_binary")
            file_libs = sum(
                1 for m in file_mods if m["type"] in {"cc_library", "cc_library_static", "cc_library_shared", "cc_library_headers"}
            )
            print(f"  - {rel}: total={len(file_mods)} (libraries={file_libs}, binaries={file_bins}, tests={file_tests})")
        return 0

    if args.kind == "all":
        names = sorted(all_names)
    elif args.kind == "targets":
        names = sorted(set(grouped["libraries"] + grouped["binaries"] + grouped["tests"]))
    else:
        names = grouped[args.kind]

    for name in names:
        print(name)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
