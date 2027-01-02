#!/usr/bin/env python3
"""Merge Adamz Recovery security auditor outputs into JSON and Markdown reports."""
from __future__ import annotations

import argparse
import datetime as dt
import json
import subprocess
import sys
from pathlib import Path

REQUIRED_FINDING_FIELDS = (
    "finding_id",
    "severity",
    "affected_file",
    "location",
    "vulnerability_description",
    "reproduction_scenario",
    "recommended_remediation",
    "regression_test_reference",
    "verification_status",
)

UNAUTOMATABLE_LIMITATIONS = [
    "Real physical power-loss behavior across flash translation layers (FTL/UFS/eMMC) cannot be proven by host POSIX tests.",
    "SELinux policy enforcement, dm-verity, AVB verified boot, and bootloader lock states require on-device validation.",
    "Native TWRP touch/UI boundary authenticity (trusted user presence) is not exercised by host unit tests.",
    "Hardware block-device I/O errors, kernel renameat2() support on older kernels, and mount propagation races require target-kernel testing.",
    "Static analysis is lexical/syntactic and does not perform full C++ AST/macro expansion or inter-procedural taint tracking.",
    "This report does NOT constitute a production security certification.",
]


def git_info(repo: Path) -> tuple[str, str]:
    try:
        sha = subprocess.check_output(["git", "-C", str(repo), "rev-parse", "HEAD"], text=True).strip()
        branch = subprocess.check_output(["git", "-C", str(repo), "branch", "--show-current"], text=True).strip()
        return sha, branch or "detached"
    except (subprocess.SubprocessError, OSError):
        return "unknown", "unknown"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", action="append", required=True, type=Path, help="Auditor JSON input file (repeatable)")
    parser.add_argument("--expected-auditor", action="append", default=[], help="Auditor name required to be present and verified")
    parser.add_argument("--json-out", required=True, type=Path, help="Combined JSON report path")
    parser.add_argument("--md-out", required=True, type=Path, help="Combined Markdown report path")
    parser.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--fail-on-critical", action="store_true")
    parser.add_argument("--require-all-verified", action="store_true")
    args = parser.parse_args()

    auditors = []
    all_findings = []
    unverified_checks = []
    present_names = set()

    for path in args.input:
        if not path.is_file():
            unverified_checks.append(f"Missing auditor output file: {path}")
            continue
        data = json.loads(path.read_text(encoding="utf-8"))
        name = data.get("auditor", path.stem)
        present_names.add(name)
        auditors.append({
            "auditor": name,
            "status": data.get("status", "unverified"),
            "total_checks": data.get("total_checks", len(data.get("findings", []))),
            "confirmed_findings": data.get("confirmed_findings", 0),
            "confirmed_critical": data.get("confirmed_critical", 0),
            "needs_review": data.get("needs_review", 0),
            "suppressed_documented": data.get("suppressed_documented", 0),
            "unverified": data.get("unverified", 0),
        })
        for finding in data.get("findings", []):
            for field in REQUIRED_FINDING_FIELDS:
                if field not in finding:
                    raise SystemExit(f"ERROR: finding in {path} missing required field `{field}`")
            all_findings.append(finding)
            if finding["verification_status"] == "unverified":
                unverified_checks.append(f"{finding['finding_id']}: {finding['vulnerability_description']}")

    for expected in args.expected_auditor:
        if expected not in present_names:
            unverified_checks.append(f"Required auditor did not run or produced no report: {expected}")

    by_status: dict[str, int] = {}
    by_severity: dict[str, int] = {}
    review_categories: dict[str, int] = {}
    confirmed_critical = []
    for f in all_findings:
        st = f["verification_status"]
        sev = f["severity"]
        by_status[st] = by_status.get(st, 0) + 1
        by_severity[sev] = by_severity.get(sev, 0) + 1
        if st == "needs_review":
            cat = f.get("review_category", "general_review")
            review_categories[cat] = review_categories.get(cat, 0) + 1
        if st == "confirmed_finding" and sev == "critical":
            confirmed_critical.append(f)

    sha, branch = git_info(args.repo_root)
    overall = (
        "FAIL_CRITICAL" if confirmed_critical
        else ("PARTIAL_UNVERIFIED" if unverified_checks else "PASS_WITH_REVIEW" if by_status.get("needs_review", 0) or by_status.get("confirmed_finding", 0) else "PASS")
    )

    report = {
        "schema_version": "1.0",
        "generated_at": dt.datetime.now(dt.timezone.utc).isoformat(),
        "git_commit": sha,
        "branch": branch,
        "overall_status": overall,
        "disclaimer": "Automated defensive audit report only. NOT a production security certification.",
        "summary_counts": {
            "total_records": len(all_findings),
            "confirmed_critical": len(confirmed_critical),
            "by_status": by_status,
            "by_severity": by_severity,
            "needs_review_by_category": dict(sorted(review_categories.items())),
            "unverified_checks": len(unverified_checks),
        },
        "auditors": auditors,
        "unverified_checks": unverified_checks,
        "limitations": UNAUTOMATABLE_LIMITATIONS,
        "findings": all_findings,
    }

    args.json_out.parent.mkdir(parents=True, exist_ok=True)
    args.json_out.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")

    md = [
        "# Adamz Recovery Security & Reliability Audit Report",
        "",
        "> **Disclaimer:** Automated defensive audit output only. **NOT** a production security certification.",
        "",
        f"- **Overall status:** `{overall}`",
        f"- **Generated at (UTC):** `{report['generated_at']}`",
        f"- **Branch / Commit:** `{branch}` @ `{sha[:12]}`",
        f"- **Confirmed critical findings:** `{len(confirmed_critical)}`",
        f"- **Unverified checks:** `{len(unverified_checks)}`",
        "",
        "## Auditor Summary",
        "",
        "| Auditor | Status | Total | Confirmed | Critical | Needs Review | Suppressed | Unverified |",
        "|---|---|---:|---:|---:|---:|---:|---:|",
    ]
    for a in auditors:
        md.append(
            f"| `{a['auditor']}` | `{a['status']}` | {a['total_checks']} | {a['confirmed_findings']} | "
            f"{a['confirmed_critical']} | {a['needs_review']} | {a['suppressed_documented']} | {a['unverified']} |"
        )

    if review_categories:
        md += ["", "## Needs-Review Breakdown", ""]
        for cat, cnt in sorted(review_categories.items()):
            md.append(f"- `{cat}`: {cnt}")

    if unverified_checks:
        md += ["", "## Unverified Checks (NOT Passed)", ""]
        for item in unverified_checks:
            md.append(f"- {item}")

    actionable = [f for f in all_findings if f["verification_status"] in ("confirmed_finding", "needs_review", "unverified")]
    md += ["", f"## Actionable Findings ({len(actionable)})", ""]
    if not actionable:
        md.append("No confirmed findings, needs-review items, or unverified checks recorded.")
    else:
        md.append("| ID | Severity | Status | File & Location | Description | Remediation | Test Ref |")
        md.append("|---|---|---|---|---|---|---|")
        for f in actionable[:200]:
            desc = f["vulnerability_description"].replace("|", "\\|").replace("\n", " ")
            rem = f["recommended_remediation"].replace("|", "\\|").replace("\n", " ")
            md.append(
                f"| `{f['finding_id']}` | `{f['severity']}` | `{f['verification_status']}` | "
                f"`{f['affected_file']}` ({f['location']}) | {desc} | {rem} | `{f['regression_test_reference']}` |"
            )
        if len(actionable) > 200:
            md.append(f"\n_Showing first 200 of {len(actionable)} actionable items; see JSON report for full list._")

    verified = [f for f in all_findings if f["verification_status"] == "verified_pass"]
    md += ["", f"## Verified Passing Checks ({len(verified)})", ""]
    for f in verified:
        md.append(f"- **`{f['finding_id']}`** (`{f['severity']}`): {f['vulnerability_description']} — ref `{f['regression_test_reference']}`")

    md += ["", "## Limitations & Checks That Cannot Be Automated", ""]
    for lim in UNAUTOMATABLE_LIMITATIONS:
        md.append(f"- {lim}")

    args.md_out.parent.mkdir(parents=True, exist_ok=True)
    args.md_out.write_text("\n".join(md) + "\n", encoding="utf-8")

    print(
        f"[report] status={overall} records={len(all_findings)} confirmed_critical={len(confirmed_critical)} "
        f"unverified={len(unverified_checks)} -> {args.json_out}, {args.md_out}"
    )

    if args.fail_on_critical and confirmed_critical:
        return 1
    if args.require_all_verified and unverified_checks:
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
