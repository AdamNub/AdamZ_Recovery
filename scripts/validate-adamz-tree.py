#!/usr/bin/env python3
"""Validate Adamz source manifests and native build-file references."""
from __future__ import annotations

import argparse
import json
import re
import shutil
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SHA_RE = re.compile(r"^[0-9a-f]{40}$")


def fail(message: str) -> None:
    raise SystemExit(f"ERROR: {message}")


def verify_commit(url: str, revision: str, label: str, patches: list[Path] | None = None) -> None:
    with tempfile.TemporaryDirectory(prefix="adamz-revision-") as temp:
        subprocess.run(["git", "init", "-q", temp], check=True, timeout=30)
        try:
            subprocess.run(
                ["git", "-C", temp, "fetch", "--quiet", "--no-tags",
                 "--depth=1", url, revision],
                check=True, timeout=180,
            )
            subprocess.run(
                ["git", "-C", temp, "cat-file", "-e", "FETCH_HEAD^{commit}"],
                check=True, timeout=30,
            )
            if patches:
                subprocess.run(
                    ["git", "-C", temp, "checkout", "--quiet", "--detach", "FETCH_HEAD"],
                    check=True, timeout=60,
                )
                for patch in patches:
                    subprocess.run(
                        ["git", "-C", temp, "apply", "--ignore-whitespace", "--unidiff-zero", "--check", str(patch)],
                        check=True, timeout=30,
                    )
                    subprocess.run(
                        ["git", "-C", temp, "apply", "--ignore-whitespace", "--unidiff-zero", str(patch)],
                        check=True, timeout=30,
                    )
                portrait = ET.parse(Path(temp) / "gui/theme/common/portrait.xml").getroot()
                pages = {node.get("name") for node in portrait.iter("page")}
                if not {"main2", "adamz_appearance"}.issubset(pages):
                    fail("Adamz TWRP theme is missing its dashboard or appearance page")
                if sum(1 for _ in portrait.iter("glass")) < 10:
                    fail("Adamz TWRP theme is missing glass surfaces")
                if sum(1 for action in portrait.iter("action")
                       if action.get("function") == "adamz_workflow") < 7:
                    fail("Adamz portrait dashboard actions are not routed through Core dispatch")
                color_variables = (
                    "background_color", "accent_color", "accent_color_semitransparent",
                    "text_color", "text_button_color", "text_success_color", "text_fail_color",
                    "highlight_color", "caps_highlight_color", "warning", "error", "highlight",
                    "fileselector_linecolor", "fileselector_highlight_color",
                    "tw_adamz_mode", "tw_adamz_reduce_motion", "tw_adamz_high_contrast",
                )
                layout_variables = (
                    "adamz_header_y", "adamz_header_height", "adamz_card_width",
                    "adamz_card_height", "adamz_row2a_y", "adamz_row8_y",
                    "adamz_row13a_y", "adamz_row19_y", "adamz_dock_y",
                    "adamz_dock_height", "adamz_dock_button_width",
                    "adamz_dock_button_height", "adamz_dock1_x", "adamz_dock2_x",
                    "adamz_dock3_x", "adamz_dock4_x", "adamz_corner_radius",
                    "adamz_blur_radius",
                )
                for variant, expected_width, expected_dock_y in (
                    ("portrait_hdpi", "468", "1568"),
                    ("portrait_mdpi", "210", "640"),
                ):
                    ui_theme = ET.parse(Path(temp) / f"gui/theme/{variant}/ui.xml").getroot()
                    variables = {node.get("name"): node for node in ui_theme.iter("variable")}
                    for name in color_variables + layout_variables:
                        if name not in variables:
                            fail(f"Adamz {variant} is missing variable {name}")
                        if variables[name].get("persist") != "1":
                            fail(f"Adamz {variant} variable {name} is not persistent")
                    if variables["adamz_card_width"].get("value") != expected_width or \
                       variables["adamz_dock_y"].get("value") != expected_dock_y:
                        fail(f"Adamz {variant} responsive layout metrics are incorrect")

                landscape = ET.parse(Path(temp) / "gui/theme/common/landscape.xml").getroot()
                landscape_pages = {node.get("name") for node in landscape.iter("page")}
                if not {"main2", "adamz_appearance"}.issubset(landscape_pages):
                    fail("Adamz landscape theme is missing its dashboard or appearance page")
                if sum(1 for _ in landscape.iter("glass")) < 10:
                    fail("Adamz landscape theme is missing glass surfaces")
                if sum(1 for action in landscape.iter("action")
                       if action.get("function") == "adamz_workflow") < 7:
                    fail("Adamz landscape dashboard actions are not routed through Core dispatch")
                for variant, expected_width, expected_dock_y in (
                    ("landscape_hdpi", "888", "980"),
                    ("landscape_mdpi", "370", "390"),
                ):
                    ui_theme = ET.parse(Path(temp) / f"gui/theme/{variant}/ui.xml").getroot()
                    variables = {node.get("name"): node for node in ui_theme.iter("variable")}
                    for name in color_variables + layout_variables:
                        if name not in variables:
                            fail(f"Adamz {variant} is missing variable {name}")
                        if variables[name].get("persist") != "1":
                            fail(f"Adamz {variant} variable {name} is not persistent")
                    if variables["adamz_card_width"].get("value") != expected_width or \
                       variables["adamz_dock_y"].get("value") != expected_dock_y:
                        fail(f"Adamz {variant} responsive layout metrics are incorrect")

                compiler = shutil.which("clang++") or shutil.which("c++")
                if compiler:
                    adapter_source = ROOT / "platform/adamz/ui-framework/src/minui_glass_canvas.cpp"
                    factory_source = ROOT / "platform/adamz/ui-framework/src/twrp_glass_panel_factory.cpp"
                    # Compile both TWRP-facing translation units against pinned headers and API shims.
                    adamz_include_args = []
                    for include_dir in sorted((ROOT / "platform/adamz").glob("*/include")):
                        if include_dir.is_dir():
                            adamz_include_args.extend(["-I", str(include_dir)])
                    subprocess.run(
                        [compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                         "-fsyntax-only", "-I", str(ROOT / "tests/twrp-stubs"),
                         "-I", temp, "-I", str(Path(temp) / "gui/include"),
                         "-I", str(Path(temp) / "minuitwrp/include")] +
                        adamz_include_args + [str(adapter_source), str(factory_source)],
                        check=True, timeout=60,
                    )
        except (subprocess.CalledProcessError, subprocess.TimeoutExpired, ET.ParseError) as exc:
            fail(f"{label}: pinned commit {revision} could not be fetched from {url}: {exc}")


def validate_manifest(verify_remote: bool) -> None:
    manifest_path = ROOT / "manifests/adamz-nashc.xml"
    lock_path = ROOT / "manifests/source-lock.json"
    try:
        manifest = ET.parse(manifest_path).getroot()
    except (ET.ParseError, OSError) as exc:
        fail(f"cannot parse {manifest_path.relative_to(ROOT)}: {exc}")
    try:
        lock = json.loads(lock_path.read_text(encoding="utf-8"))
    except (json.JSONDecodeError, OSError) as exc:
        fail(f"cannot parse {lock_path.relative_to(ROOT)}: {exc}")

    if manifest.tag != "manifest":
        fail("local manifest root element must be <manifest>")
    remotes = {}
    for node in manifest.findall("remote"):
        name, fetch = node.get("name"), node.get("fetch")
        if not name or not fetch or name in remotes:
            fail("manifest contains a malformed or duplicate remote")
        remotes[name] = fetch

    entries = {}
    project_paths = set()
    nodes = list(manifest.findall("project")) + list(manifest.findall("extend-project"))
    for node in nodes:
        name, revision = node.get("name"), node.get("revision")
        if not name or not revision or name in entries:
            fail("manifest contains a malformed or duplicate project/extend-project")
        if not SHA_RE.fullmatch(revision):
            fail(f"{name}: revision must be a full 40-character commit SHA")
        remote = node.get("remote")
        if remote and remote not in remotes:
            fail(f"{name}: references undefined remote {remote}")
        path = node.get("path")
        if path:
            normalized = Path(path).as_posix().strip("/")
            if normalized in project_paths:
                fail(f"duplicate manifest checkout path: {normalized}")
            project_paths.add(normalized)
        entries[name] = (revision, path)

    upstream = lock.get("upstream_manifest", {})
    upstream_commit = upstream.get("commit")
    upstream_url = upstream.get("repository")
    if not isinstance(upstream_commit, str) or not SHA_RE.fullmatch(upstream_commit):
        fail("upstream_manifest.commit must be a full 40-character commit SHA")
    if not isinstance(upstream_url, str) or not upstream_url.startswith("https://github.com/"):
        fail("upstream_manifest.repository must be a public GitHub URL")
    if verify_remote:
        verify_commit(upstream_url, upstream_commit, "upstream manifest")

    pinned = lock.get("pinned_projects")
    if not isinstance(pinned, list) or not pinned:
        fail("source-lock.json must contain pinned_projects")
    lock_names = set()
    lock_paths = set()
    for item in pinned:
        name, revision, owner, path = (item.get(k) for k in ("name", "revision", "remote", "path"))
        if not all(isinstance(v, str) and v for v in (name, revision, owner, path)):
            fail("source lock contains a project with missing name/revision/remote/path")
        if name in lock_names:
            fail(f"duplicate source-lock project: {name}")
        lock_names.add(name)
        if not SHA_RE.fullmatch(revision):
            fail(f"{name}: source-lock revision must be a full commit SHA")
        normalized = Path(path).as_posix().strip("/")
        if normalized in lock_paths:
            fail(f"duplicate source-lock checkout path: {normalized}")
        lock_paths.add(normalized)
        if name not in entries:
            fail(f"{name}: source-lock entry is absent from local manifest")
        xml_revision, xml_path = entries[name]
        if xml_revision != revision:
            fail(f"{name}: manifest revision differs from source-lock.json")
        if xml_path and Path(xml_path).as_posix().strip("/") != normalized:
            fail(f"{name}: manifest path differs from source-lock.json")
        if verify_remote:
            ui_patches = None
            if name == "android_bootable_recovery":
                ui_patches = [
                    ROOT / "ui/adamz/patches/0001-twrp-glass-panel.patch",
                    ROOT / "ui/adamz/patches/0002-adamz-dashboard-theme.patch",
                    ROOT / "ui/adamz/patches/0003-adamz-landscape-dashboard.patch",
                ]
            verify_commit(f"https://github.com/{owner}/{name}.git", revision, name, ui_patches)

    for name in entries:
        if name not in lock_names:
            fail(f"{name}: manifest project is missing from source-lock.json")
    if lock.get("release_lock_complete") is not False:
        fail("nashc bootstrap lock must remain explicitly marked incomplete")
    print(f"Manifest/lock validation: OK ({len(entries)} manifest entries, {len(pinned)} pinned projects)")


def validate_build_files() -> None:
    errors = []
    module_names = {}
    for bp in ROOT.rglob("Android.bp"):
        if ".git" in bp.parts:
            continue
        text = bp.read_text(encoding="utf-8")
        for name in re.findall(r'\bname\s*:\s*"([^"]+)"', text):
            module_names.setdefault(name, []).append(bp.relative_to(ROOT).as_posix())
        for block in re.findall(r"\bsrcs\s*:\s*\[([\s\S]*?)\]", text):
            for source in re.findall(r'"([^"]+\.(?:cpp|cc|c|S|s))"', block):
                candidate = (bp.parent / source).resolve()
                if not candidate.is_file():
                    errors.append(f"{bp.relative_to(ROOT)}: missing Soong source {source}")

    for name, locations in module_names.items():
        if len(locations) > 1:
            errors.append(f"duplicate Soong module {name}: {', '.join(locations)}")

    cmake = ROOT / "platform/adamz/core/CMakeLists.txt"
    content = cmake.read_text(encoding="utf-8")
    library_match = re.search(r"add_library\(adamz_core([\s\S]*?)\n\)", content)
    cmake_sources = set()
    if not library_match:
        errors.append("CMakeLists.txt: add_library(adamz_core) declaration not found")
    else:
        for source in re.findall(r'"((?:\.\.?/)?[A-Za-z0-9_./-]+\.(?:cpp|cc|c))"', library_match.group(1)):
            candidate = (cmake.parent / source).resolve()
            if not candidate.is_file():
                errors.append(f"CMakeLists.txt: missing library source {source}")
            else:
                cmake_sources.add(candidate.relative_to(ROOT).as_posix())

    root_bp = ROOT / "platform/adamz/Android.bp"
    root_text = root_bp.read_text(encoding="utf-8")
    module_match = re.search(
        r'cc_library_static\s*\{(?=[\s\S]*?name\s*:\s*"libadamz_core")[\s\S]*?\n\}',
        root_text,
    )
    soong_sources = set()
    if not module_match:
        errors.append("platform/adamz/Android.bp: canonical libadamz_core module not found")
    else:
        srcs_match = re.search(r"srcs\s*:\s*\[([\s\S]*?)\]", module_match.group(0))
        if not srcs_match:
            errors.append("libadamz_core: srcs list missing")
        else:
            for source in re.findall(r'"([^"]+\.(?:cpp|cc|c|S|s))"', srcs_match.group(1)):
                candidate = (root_bp.parent / source).resolve()
                if candidate.is_file():
                    soong_sources.add(candidate.relative_to(ROOT).as_posix())

    android_only = {
        "platform/adamz/device-framework/src/boringssl_ed25519_verifier.cpp",
        "platform/adamz/device-framework/src/bionic_system_property_reader.cpp",
        "platform/adamz/device-framework/src/boringssl_sha256_provider.cpp",
    }
    if cmake_sources and soong_sources:
        missing = cmake_sources - soong_sources
        extra = soong_sources - cmake_sources - android_only
        if missing:
            errors.append("libadamz_core omits CMake sources: " + ", ".join(sorted(missing)))
        if extra:
            errors.append("libadamz_core has unclassified Android sources: " + ", ".join(sorted(extra)))
        if not android_only.issubset(soong_sources):
            errors.append("libadamz_core is missing Android-only BoringSSL/property adapter sources")

    # Every CTest source must also have an Android Soong test module.
    cmake_test_sources = set()
    for target, source in re.findall(r"add_executable\((\w+)\s+([^)]+)\)", content):
        if target == "adamz_liblp_decoder_fuzzer":
            continue
        cmake_test_sources.add(Path(source.strip()).name)
    soong_test_sources = set()
    for bp in ROOT.rglob("Android.bp"):
        text = bp.read_text(encoding="utf-8")
        for block in re.findall(r"cc_test\s*\{([\s\S]*?)\n\}", text):
            srcs = re.search(r"srcs\s*:\s*\[([\s\S]*?)\]", block)
            if srcs:
                soong_test_sources.update(
                    Path(source).name
                    for source in re.findall(r'"([^"]+\.(?:cpp|cc|c))"', srcs.group(1))
                )
    tests_missing_in_soong = cmake_test_sources - soong_test_sources
    if tests_missing_in_soong:
        errors.append("CMake tests without Soong test modules: " + ", ".join(sorted(tests_missing_in_soong)))

    # The TWRP GUI patch links a dedicated minui adapter into libguitwrp.
    ui_module_blocks = re.findall(
        r'cc_library_static\s*\{([\s\S]*?)\n\}', root_text
    )
    ui_block = next(
        (block for block in ui_module_blocks
         if re.search(r'name\s*:\s*"libadamz_twrp_ui"', block)),
        None,
    )
    if ui_block is None:
        errors.append("platform/adamz/Android.bp: libadamz_twrp_ui module is missing")
    else:
        for required in (
            "ui-framework/src/minui_glass_canvas.cpp",
            "ui-framework/src/twrp_glass_panel_factory.cpp",
        ):
            if f'"{required}"' not in ui_block:
                errors.append(f"libadamz_twrp_ui omits required adapter source: {required}")
        static_match = re.search(r'static_libs\s*:\s*\[([\s\S]*?)\]', ui_block)
        shared_match = re.search(r'shared_libs\s*:\s*\[([\s\S]*?)\]', ui_block)
        if not static_match or '"libadamz_core"' not in static_match.group(1):
            errors.append("libadamz_twrp_ui must link libadamz_core")
        if not shared_match or '"libminuitwrp"' not in shared_match.group(1):
            errors.append("libadamz_twrp_ui must link libminuitwrp")

    twrp_gui_bp = ROOT / "bootable/recovery/gui/Android.bp"
    if twrp_gui_bp.exists():
        gui_build = twrp_gui_bp.read_text(encoding="utf-8")
        if '"libadamz_twrp_ui"' not in gui_build:
            errors.append("pinned TWRP libguitwrp does not link libadamz_twrp_ui")
    else:
        # The TWRP tree is not part of the durable repository; verify the
        # integration reference in the maintained patch instead.
        gui_patch = (ROOT / "ui/adamz/patches/0001-twrp-glass-panel.patch").read_text(
            encoding="utf-8"
        )
        if '"libadamz_twrp_ui"' not in gui_patch:
            errors.append("Adamz TWRP GUI patch does not link libadamz_twrp_ui")

    # Verify the ROM diagnostics daemon and its static core library are declared.
    if not re.search(r'cc_library_static\s*\{(?=[\s\S]*?name\s*:\s*"libadamz_rom_diagnostics_core")[\s\S]*?\n\}', root_text):
        errors.append("platform/adamz/Android.bp: libadamz_rom_diagnostics_core module is missing")
    daemon_match = re.search(
        r'cc_binary\s*\{(?=[\s\S]*?name\s*:\s*"adamz-rom-diagnostics")[\s\S]*?\n\}',
        root_text,
    )
    if not daemon_match:
        errors.append("platform/adamz/Android.bp: adamz-rom-diagnostics cc_binary module is missing")
    elif '"libadamz_rom_diagnostics_core"' not in daemon_match.group(0):
        errors.append("adamz-rom-diagnostics must link libadamz_rom_diagnostics_core")

    if errors:
        for error in errors:
            print(f"ERROR: {error}", file=sys.stderr)
        raise SystemExit(1)
    print(f"Build-file validation: OK ({len(module_names)} unique Soong modules; CMake and Soong library sources match)")


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--verify-remote-revisions", action="store_true")
    args = parser.parse_args()
    validate_manifest(args.verify_remote_revisions)
    validate_build_files()


if __name__ == "__main__":
    main()
