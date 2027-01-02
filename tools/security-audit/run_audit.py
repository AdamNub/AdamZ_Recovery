#!/usr/bin/env python3
"""Orchestrator for the Adamz Recovery Security & Reliability Audit Framework.

Compiles and runs the C++17 dynamic auditors against real platform/adamz
sources, runs the static security analyzer and its fixture self-tests, and
generates unified JSON + Markdown reports.
"""
from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
AUDIT_DIR = Path(__file__).resolve().parent


def find_compiler() -> str:
    for candidate in ("clang++", "g++", "c++"):
        path = shutil.which(candidate)
        if path:
            return path
    raise SystemExit("ERROR: No C++17 compiler (clang++ or g++) found.")


def include_flags() -> list[str]:
    flags = ["-I", str(AUDIT_DIR / "include")]
    for inc in sorted((ROOT / "platform/adamz").glob("*/include")):
        if inc.is_dir():
            flags.extend(["-I", str(inc)])
    return flags


def compile_binary(compiler: str, out_bin: Path, sources: list[Path], log_path: Path) -> None:
    cmd = [compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-pthread"]
    cmd.extend(include_flags())
    cmd.extend(str(s) for s in sources)
    cmd.extend(["-o", str(out_bin)])
    res = subprocess.run(cmd, capture_output=True, text=True)
    log_path.write_text(f"$ {' '.join(cmd)}\n\nSTDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}\n", encoding="utf-8")
    if res.returncode != 0:
        print(f"ERROR: compile failed for {out_bin.name} (see {log_path})", file=sys.stderr)
        print(res.stderr, file=sys.stderr)
        raise SystemExit(res.returncode)


def run_step(label: str, cmd: list[str], log_path: Path) -> int:
    res = subprocess.run(cmd, capture_output=True, text=True)
    log_path.write_text(f"$ {' '.join(cmd)}\n\nSTDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}\n", encoding="utf-8")
    if res.stdout:
        print(res.stdout, end="")
    if res.stderr:
        print(res.stderr, end="", file=sys.stderr)
    return res.returncode


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    default_out = Path(os.environ.get("TMPDIR") or tempfile.gettempdir()) / "adamz-security-audit"
    parser.add_argument("--out-dir", type=Path, default=default_out, help="Directory for binaries, logs, and reports")
    parser.add_argument("--fail-on-critical", action="store_true", help="Exit non-zero if any confirmed critical finding exists")
    parser.add_argument("--require-all-verified", action="store_true", help="Exit non-zero if any required auditor/check is unverified")
    parser.add_argument("--skip-static-repo-scan", action="store_true", help="Run only dynamic auditors and self-tests")
    args = parser.parse_args()

    out_dir = args.out_dir.resolve()
    bin_dir = out_dir / "bin"
    log_dir = out_dir / "logs"
    bin_dir.mkdir(parents=True, exist_ok=True)
    log_dir.mkdir(parents=True, exist_ok=True)

    compiler = find_compiler()
    print(f"[audit] compiler={compiler} out_dir={out_dir}")

    p = ROOT / "platform/adamz"
    auditor_specs = [
        (
            "filesystem_security_auditor",
            AUDIT_DIR / "src/fs_security_auditor.cpp",
            [
                p / "storage/src/posix_safe_file_ops.cpp",
                p / "diagnostics/src/rom_diagnostic_record.cpp",
                p / "diagnostics/src/posix_diagnostics_retention_manager.cpp",
                p / "diagnostics/src/posix_rom_diagnostic_spool.cpp",
            ],
            out_dir / "fs_audit_findings.json",
        ),
        (
            "transaction_recovery_auditor",
            AUDIT_DIR / "src/transaction_recovery_auditor.cpp",
            [
                p / "core/src/operation_journal.cpp",
                p / "backup/src/backup_archive_startup_recovery.cpp",
                p / "diagnostics/src/rom_diagnostic_record.cpp",
                p / "diagnostics/src/posix_diagnostics_retention_manager.cpp",
                p / "diagnostics/src/posix_rom_diagnostic_spool.cpp",
            ],
            out_dir / "tx_audit_findings.json",
        ),
        (
            "authorization_security_auditor",
            AUDIT_DIR / "src/authorization_security_auditor.cpp",
            [
                p / "security/src/authorization.cpp",
                p / "backup/src/authorization_file_restore_approval_gate.cpp",
                p / "backup/src/authorization_backup_create_approval_gate.cpp",
            ],
            out_dir / "auth_audit_findings.json",
        ),
        (
            "archive_restore_security_auditor",
            AUDIT_DIR / "src/archive_restore_security_auditor.cpp",
            [
                p / "backup/src/posix_backup_archive_store.cpp",
                p / "backup/src/posix_file_backup_archive.cpp",
                p / "backup/src/posix_file_restore_service.cpp",
            ],
            out_dir / "archive_restore_audit_findings.json",
        ),
        (
            "diagnostics_retention_auditor",
            AUDIT_DIR / "src/diagnostics_retention_auditor.cpp",
            [
                p / "diagnostics/src/posix_boot_diagnostics_store.cpp",
                p / "diagnostics/src/posix_diagnostic_export_writer.cpp",
                p / "diagnostics/src/posix_diagnostics_retention_manager.cpp",
                p / "diagnostics/src/posix_rom_diagnostic_spool.cpp",
                p / "diagnostics/src/rom_diagnostic_record.cpp",
            ],
            out_dir / "diagnostics_retention_audit_findings.json",
        ),
        (
            "storage_mount_identity_auditor",
            AUDIT_DIR / "src/storage_mount_identity_auditor.cpp",
            [
                p / "storage/src/posix_read_only_storage_provider.cpp",
                p / "storage/src/registered_storage_directory_provider.cpp",
            ],
            out_dir / "storage_mount_identity_audit_findings.json",
        ),
        (
            "device_trust_mapping_auditor",
            AUDIT_DIR / "src/device_trust_mapping_auditor.cpp",
            [
                p / "device-framework/src/logical_metadata.cpp",
                p / "device-framework/src/logical_metadata_decoder.cpp",
                p / "device-framework/src/partition_safety_guard.cpp",
                p / "device-framework/src/posix_profile_trust_store_persistence.cpp",
                p / "security/src/authorization.cpp",
            ],
            out_dir / "device_trust_mapping_audit_findings.json",
        ),
    ]

    report_inputs: list[Path] = []
    expected_auditors: list[str] = []

    for name, main_src, deps, json_out in auditor_specs:
        expected_auditors.append(name)
        exe = bin_dir / name
        compile_binary(compiler, exe, [main_src] + deps, log_dir / f"compile-{name}.log")
        rc = run_step(name, [str(exe), str(json_out)], log_dir / f"run-{name}.log")
        if rc not in (0, 1):
            print(f"ERROR: {name} crashed with exit code {rc}", file=sys.stderr)
            return rc
        if json_out.is_file():
            report_inputs.append(json_out)

    # Run static analyzer self-test (proves planted vulnerable fixture caught & safe fixture clean).
    self_rc = run_step(
        "static_self_test",
        [sys.executable, str(AUDIT_DIR / "static_security_audit.py"), "--self-test"],
        log_dir / "static-self-test.log",
    )
    if self_rc != 0:
        print("ERROR: static security analyzer self-test failed!", file=sys.stderr)
        return 1

    if not args.skip_static_repo_scan:
        static_json = out_dir / "static_audit_findings.json"
        expected_auditors.append("static_security_audit")
        run_step(
            "static_security_audit",
            [
                sys.executable,
                str(AUDIT_DIR / "static_security_audit.py"),
                "--target", str(p),
                "--out", str(static_json),
            ],
            log_dir / "static-security-audit.log",
        )
        if static_json.is_file():
            report_inputs.append(static_json)

    report_cmd = [
        sys.executable,
        str(AUDIT_DIR / "generate_security_report.py"),
        "--repo-root", str(ROOT),
        "--json-out", str(out_dir / "security-audit-report.json"),
        "--md-out", str(out_dir / "security-audit-report.md"),
    ]
    for inp in report_inputs:
        report_cmd.extend(["--input", str(inp)])
    for exp in expected_auditors:
        report_cmd.extend(["--expected-auditor", exp])
    if args.fail_on_critical:
        report_cmd.append("--fail-on-critical")
    if args.require_all_verified:
        report_cmd.append("--require-all-verified")

    return run_step("generate_report", report_cmd, log_dir / "generate-report.log")


if __name__ == "__main__":
    raise SystemExit(main())
