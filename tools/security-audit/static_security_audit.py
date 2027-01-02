#!/usr/bin/env python3
"""Structured static security analyzer for Adamz Recovery C/C++ sources.

Uses a lightweight C/C++ tokenizer (stripping comments and string literals while
preserving line numbers) and parses call expressions, argument lists, and
enclosing scopes rather than simplistic line-by-line grep checks.

Supports documented inline suppressions:
    // adamz-audit-allow: <RULE_ID> reason=<non-empty justification>
Every suppressed item is still recorded in the report with status
`suppressed_documented` so nothing is ever hidden silently.
"""
from __future__ import annotations

import argparse
import dataclasses
import json
import re
import sys
from pathlib import Path
from typing import Iterable

ROOT = Path(__file__).resolve().parents[2]
AUDIT_DIR = Path(__file__).resolve().parent

SOURCE_EXTS = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp"}
SKIP_DIR_NAMES = {"tests", "fuzz", ".git", "out", "build"}
SUPPRESS_RE = re.compile(r"adamz-audit-allow:\s*(SA-[A-Z]+-\d+)\s+reason=(.+)")

TOKEN_RE = re.compile(
    r"""
    (?P<block_comment>/\*[\s\S]*?\*/)
    | (?P<line_comment>//[^\n]*)
    | (?P<string>"(?:\\.|[^"\\])*")
    | (?P<char>'(?:\\.|[^'\\])*')
    | (?P<ident>[A-Za-z_][A-Za-z0-9_]*)
    | (?P<number>0[xX][0-9A-Fa-f]+|0[0-7]+|[0-9]+)
    | (?P<punct>::|[(){}\[\];,.=<>!&|+\-*/%~^?:])
    | (?P<newline>\n)
    | (?P<ws>[ \t\r\f\v]+)
    | (?P<other>.)
    """,
    re.VERBOSE,
)

DANGEROUS_FS_FUNCS = {
    "mktemp": "Use mkstemp() with umask 0077 or openat(O_CREAT|O_EXCL|O_NOFOLLOW, 0600).",
    "tmpnam": "Use mkstemp() inside a private mode-0700 directory.",
    "tempnam": "Use mkstemp() inside a private mode-0700 directory.",
    "remove": "Use descriptor-relative unlinkat() after fstatat(AT_SYMLINK_NOFOLLOW).",
}

UNSAFE_EXEC_FUNCS = {"system", "popen", "execlp", "execvp"}

UNSAFE_MEM_FUNCS = {
    "gets": "Remove gets(); use bounded reads.",
    "strcpy": "Use bounded copy (strlcpy/snprintf/std::string) with length checks.",
    "strcat": "Use bounded append with explicit remaining capacity.",
    "sprintf": "Use snprintf() with checked return value.",
}

CHECKED_SYSCALLS = {
    "write", "pwrite", "read", "pread", "fsync", "fdatasync",
    "rename", "renameat", "renameat2", "unlink", "unlinkat",
    "ftruncate", "chmod", "fchmod", "chown", "fchown", "mkdir", "mkdirat",
    "link", "linkat",
}

SENSITIVE_IDENT_RE = re.compile(
    r"(password|passwd|secret|private_key|auth_token|token|credential|api_key|evidence_ref)",
    re.IGNORECASE,
)

LOG_FUNCS = {"printf", "fprintf", "syslog", "ALOGE", "ALOGW", "ALOGI", "ALOGD", "ALOGV"}


@dataclasses.dataclass
class Token:
    kind: str
    text: str
    line: int


@dataclasses.dataclass
class RuleMeta:
    rule_id: str
    severity: str
    remediation: str


RULES: dict[str, RuleMeta] = {
    "SA-FS-001": RuleMeta("SA-FS-001", "high", "Replace deprecated/path-based filesystem APIs with descriptor-relative *at() primitives."),
    "SA-FS-002": RuleMeta("SA-FS-002", "high", "Pass O_NOFOLLOW (and O_CLOEXEC) when opening files in recovery/storage/diagnostics paths."),
    "SA-EXEC-001": RuleMeta("SA-EXEC-001", "critical", "Avoid shell execution; use execve() with fixed executable path and validated argv."),
    "SA-SYS-001": RuleMeta("SA-SYS-001", "medium", "Check and handle every system-call return value or document intentional (void) casts."),
    "SA-FD-001": RuleMeta("SA-FD-001", "medium", "Ensure every opened file descriptor is closed on all paths or wrapped in RAII."),
    "SA-MEM-001": RuleMeta("SA-MEM-001", "high", "Replace unsafe C string functions and enforce explicit upper bounds on allocations and reads."),
    "SA-INT-001": RuleMeta("SA-INT-001", "high", "Guard arithmetic in allocation/size calculations against integer overflow before allocating."),
    "SA-PERM-001": RuleMeta("SA-PERM-001", "high", "Use owner-private modes (0600 files / 0700 dirs); never grant group/world write bits."),
    "SA-LOG-001": RuleMeta("SA-LOG-001", "high", "Never log credentials, tokens, passwords, private keys, or raw authorization evidence."),
}


def tokenize(text: str) -> tuple[list[Token], dict[int, dict[str, str]]]:
    tokens: list[Token] = []
    suppressions: dict[int, dict[str, str]] = {}
    line = 1
    for m in TOKEN_RE.finditer(text):
        kind = m.lastgroup or "other"
        raw = m.group(0)
        if kind == "line_comment":
            sup = SUPPRESS_RE.search(raw)
            if sup and sup.group(2).strip():
                suppressions.setdefault(line, {})[sup.group(1)] = sup.group(2).strip()
                suppressions.setdefault(line + 1, {})[sup.group(1)] = sup.group(2).strip()
        elif kind == "block_comment":
            sup = SUPPRESS_RE.search(raw)
            if sup and sup.group(2).strip():
                end_line = line + raw.count("\n")
                suppressions.setdefault(end_line, {})[sup.group(1)] = sup.group(2).strip()
                suppressions.setdefault(end_line + 1, {})[sup.group(1)] = sup.group(2).strip()
            line += raw.count("\n")
        elif kind == "newline":
            line += 1
        elif kind == "ws":
            continue
        else:
            tokens.append(Token(kind, raw, line))
            line += raw.count("\n")
    return tokens, suppressions


def match_paren(tokens: list[Token], open_idx: int) -> int:
    depth = 0
    for i in range(open_idx, len(tokens)):
        if tokens[i].text == "(":
            depth += 1
        elif tokens[i].text == ")":
            depth -= 1
            if depth == 0:
                return i
    return -1


def split_args(tokens: list[Token], open_idx: int, close_idx: int) -> list[list[Token]]:
    args: list[list[Token]] = []
    cur: list[Token] = []
    depth = 0
    for tok in tokens[open_idx + 1 : close_idx]:
        if tok.text in ("(", "[", "{"):
            depth += 1
            cur.append(tok)
        elif tok.text in (")", "]", "}"):
            depth -= 1
            cur.append(tok)
        elif tok.text == "," and depth == 0:
            args.append(cur)
            cur = []
        else:
            cur.append(tok)
    if cur or args:
        args.append(cur)
    return args


def parse_octal_mode(arg_tokens: list[Token]) -> int | None:
    if len(arg_tokens) == 1 and arg_tokens[0].kind == "number":
        txt = arg_tokens[0].text
        if txt.startswith("0") and len(txt) > 1 and all(c in "01234567" for c in txt):
            return int(txt, 8)
    return None


def has_world_or_group_write(arg_tokens: list[Token]) -> bool:
    mode = parse_octal_mode(arg_tokens)
    if mode is not None:
        return (mode & 0o022) != 0
    names = {t.text for t in arg_tokens if t.kind == "ident"}
    return bool(names & {"S_IWOTH", "S_IWGRP"})


def is_void_cast(tokens: list[Token], call_idx: int) -> bool:
    return (
        call_idx >= 3
        and tokens[call_idx - 3].text == "("
        and tokens[call_idx - 2].text == "void"
        and tokens[call_idx - 1].text == ")"
    )


def is_bare_statement_call(tokens: list[Token], call_idx: int, close_idx: int) -> bool:
    # Skip namespace qualification like ::link(...)
    start = call_idx
    if start >= 1 and tokens[start - 1].text == "::":
        start -= 1
        if start >= 1 and tokens[start - 1].kind == "ident":
            start -= 1
    prev = tokens[start - 1].text if start >= 1 else ";"
    nxt = tokens[close_idx + 1].text if close_idx + 1 < len(tokens) else ";"
    return prev in (";", "{", "}") and nxt == ";"


def scan_file(path: Path, base: Path) -> list[dict[str, str]]:
    rel = path.relative_to(base).as_posix()
    text = path.read_text(encoding="utf-8", errors="replace")
    lines = text.splitlines()
    tokens, suppressions = tokenize(text)
    findings: list[dict[str, str]] = []

    def emit(rule_id: str, line: int, desc: str, scenario: str, severity_override: str | None = None,
             remediation_override: str | None = None, status_override: str | None = None,
             review_category: str = "") -> None:
        meta = RULES[rule_id]
        sup_reason = suppressions.get(line, {}).get(rule_id)
        if sup_reason:
            status = "suppressed_documented"
            desc = f"{desc} [Suppressed: {sup_reason}]"
        else:
            status = status_override or "needs_review"
        entry = {
            "finding_id": f"{rule_id}:{rel}:{line}",
            "rule_id": rule_id,
            "severity": severity_override or meta.severity,
            "affected_file": rel,
            "location": f"line {line}",
            "vulnerability_description": desc,
            "reproduction_scenario": scenario,
            "recommended_remediation": remediation_override or meta.remediation,
            "regression_test_reference": f"static_security_audit.py:{rule_id}",
            "verification_status": status,
        }
        if status == "needs_review" and review_category:
            entry["review_category"] = review_category
        findings.append(entry)

    # Track opened fd variable names and local open-flag variables in scopes.
    brace_depth = 0
    scope_fds: list[dict[str, tuple[int, bool]]] = [{}]  # stack of {var: (line, closed_or_returned)}
    scope_flags: list[dict[str, set[str]]] = [{}]         # stack of {var: flag_idents}

    def resolve_flags(arg_tokens: list[Token]) -> set[str]:
        idents = {t.text for t in arg_tokens if t.kind == "ident"}
        resolved = set(idents)
        for name in idents:
            for sf in reversed(scope_flags):
                if name in sf:
                    resolved.update(sf[name])
                    break
        return resolved

    def flush_scope(scope: dict[str, tuple[int, bool]]) -> None:
        for var, (decl_line, handled) in scope.items():
            if not handled:
                # Classify whether a nearby RAII wrapper/helper likely owns the descriptor.
                ctx = "\n".join(lines[max(0, decl_line - 1) : min(len(lines), decl_line + 8)])
                is_raii = bool(re.search(rf"\b(ScopedFd|Fd|UniqueFd|unique_fd)\s+\w+\s*[\(\{{]\s*{re.escape(var)}\b", ctx))
                if not is_raii:
                    emit(
                        "SA-FD-001", decl_line,
                        f"File descriptor `{var}` opened at line {decl_line} has no matching close()/RAII release visible in scope.",
                        f"Inspect `{rel}:{decl_line}` for early returns or missing descriptor cleanup.",
                        review_category="fd_ownership_check",
                    )

    i = 0
    n = len(tokens)
    while i < n:
        tok = tokens[i]
        if tok.text == "{":
            brace_depth += 1
            scope_fds.append({})
            scope_flags.append({})
            i += 1
            continue
        if tok.text == "}":
            if len(scope_fds) > 1:
                flush_scope(scope_fds.pop())
                scope_flags.pop()
            brace_depth = max(0, brace_depth - 1)
            i += 1
            continue

        # Record local flag variables such as `int flags = O_WRONLY | O_NOFOLLOW;`.
        if tok.text == "=" and i >= 1 and tokens[i - 1].kind == "ident":
            lhs_name = tokens[i - 1].text
            j = i + 1
            rhs_idents: set[str] = set()
            while j < n and tokens[j].text != ";":
                if tokens[j].kind == "ident":
                    rhs_idents.add(tokens[j].text)
                j += 1
            if any(flag.startswith("O_") for flag in rhs_idents):
                scope_flags[-1][lhs_name] = rhs_idents

        # Detect close(fd) / fdopendir(fd) / return fd;
        if tok.kind == "ident" and tok.text in ("close", "fdopendir") and i + 1 < n and tokens[i + 1].text == "(":
            cidx = match_paren(tokens, i + 1)
            if cidx != -1:
                args = split_args(tokens, i + 1, cidx)
                if args and len(args[0]) == 1 and args[0][0].kind == "ident":
                    v = args[0][0].text
                    for sc in reversed(scope_fds):
                        if v in sc:
                            sc[v] = (sc[v][0], True)
                            break
        if tok.kind == "ident" and tok.text == "return":
            # If returning an fd variable directly, ownership transfers to caller.
            if i + 1 < n and tokens[i + 1].kind == "ident":
                v = tokens[i + 1].text
                for sc in reversed(scope_fds):
                    if v in sc:
                        sc[v] = (sc[v][0], True)
                        break

        # Detect member-call vs free call.
        is_member = i >= 1 and tokens[i - 1].text in (".", "->")
        if tok.kind == "ident" and not is_member and i + 1 < n and tokens[i + 1].text == "(":
            name = tok.text
            cidx = match_paren(tokens, i + 1)
            if cidx != -1:
                args = split_args(tokens, i + 1, cidx)
                line_no = tok.line

                # SA-FS-001: dangerous filesystem APIs
                if name in DANGEROUS_FS_FUNCS:
                    emit("SA-FS-001", line_no, f"Call to `{name}()` detected.", f"Review `{rel}:{line_no}`.",
                         remediation_override=DANGEROUS_FS_FUNCS[name], review_category="deprecated_fs_api")

                # SA-EXEC-001: unsafe shell execution
                if name in UNSAFE_EXEC_FUNCS:
                    emit("SA-EXEC-001", line_no, f"Unsafe execution API `{name}()` detected.",
                         f"Verify `{rel}:{line_no}` cannot be reached with untrusted input.",
                         severity_override="critical", status_override="confirmed_finding")

                # SA-MEM-001: unsafe C string APIs
                if name in UNSAFE_MEM_FUNCS:
                    emit("SA-MEM-001", line_no, f"Unsafe memory/string API `{name}()` detected.",
                         f"Inspect buffer bounds at `{rel}:{line_no}`.",
                         remediation_override=UNSAFE_MEM_FUNCS[name],
                         status_override="confirmed_finding" if name in {"gets", "strcpy", "strcat"} else "needs_review",
                         review_category="unsafe_c_string")

                # SA-FS-002 + SA-PERM-001 + SA-FD-001: open() / openat()
                if name in ("open", "openat"):
                    flag_idx = 1 if name == "open" else 2
                    mode_idx = flag_idx + 1
                    if len(args) > flag_idx:
                        flag_idents = resolve_flags(args[flag_idx])
                        path_str = " ".join(t.text for t in args[flag_idx - 1])
                        is_proc_dev = ("/proc/" in path_str or "/dev/" in path_str)
                        if "O_NOFOLLOW" not in flag_idents and not is_proc_dev:
                            emit("SA-FS-002", line_no,
                                 f"`{name}()` missing `O_NOFOLLOW` flag.",
                                 f"Pre-plant a symlink at target path passed to `{name}()` at `{rel}:{line_no}`.",
                                 status_override="confirmed_finding")
                    if len(args) > mode_idx and has_world_or_group_write(args[mode_idx]):
                        emit("SA-PERM-001", line_no,
                             f"`{name}()` grants group/world write permission bits.",
                             f"Invoke `{name}()` with umask 0 at `{rel}:{line_no}` and inspect resulting mode.",
                             status_override="confirmed_finding")
                    # Track fd variable assigned from open/openat: `int fd = open(...)` or `fd = open(...)`
                    if i >= 2 and tokens[i - 1].text == "=" and tokens[i - 2].kind == "ident":
                        fd_var = tokens[i - 2].text
                        # Exclude struct member or RAII wrapper construction like ScopedFd fd(open(...))
                        scope_fds[-1][fd_var] = (line_no, False)

                # SA-PERM-001: mkdir/mkdirat/chmod/fchmod
                if name in ("mkdir", "chmod", "fchmod") and len(args) >= 2:
                    if has_world_or_group_write(args[1]):
                        emit("SA-PERM-001", line_no,
                             f"`{name}()` grants group/world write permission bits.",
                             f"Check created/updated mode at `{rel}:{line_no}`.",
                             status_override="confirmed_finding")
                if name == "mkdirat" and len(args) >= 3:
                    if has_world_or_group_write(args[2]):
                        emit("SA-PERM-001", line_no,
                             f"`mkdirat()` grants group/world write permission bits.",
                             f"Check created mode at `{rel}:{line_no}`.",
                             status_override="confirmed_finding")

                # SA-SYS-001: unchecked system call return value
                if name in CHECKED_SYSCALLS:
                    if is_bare_statement_call(tokens, i, cidx):
                        emit("SA-SYS-001", line_no,
                             f"Return value of syscall `{name}()` is ignored.",
                             f"Inject error return on `{name}()` at `{rel}:{line_no}`.",
                             severity_override="high", status_override="confirmed_finding")
                    elif is_void_cast(tokens, i):
                        # Lower severity; explicit cast requires review unless documented.
                        emit("SA-SYS-001", line_no,
                             f"Return value of syscall `{name}()` is explicitly discarded via `(void)`.",
                             f"Confirm failure of `{name}()` at `{rel}:{line_no}` cannot cause data corruption or security bypass.",
                             severity_override="low", status_override="needs_review",
                             review_category="explicit_void_syscall")

                # SA-MEM-001 + SA-INT-001: malloc / calloc / read with arithmetic size
                if name in ("malloc", "calloc", "realloc"):
                    size_expr = " ".join(t.text for a in args for t in a)
                    if "*" in size_expr:
                        emit("SA-INT-001", line_no,
                             f"Allocation `{name}({size_expr})` performs unchecked multiplication.",
                             f"Supply large operands causing size_t wraparound at `{rel}:{line_no}`.",
                             status_override="confirmed_finding")
                    if name == "malloc" and args and any(t.kind == "ident" for t in args[0]):
                        # Check preceding lines for obvious cap/bound check
                        ctx = "\n".join(lines[max(0, line_no - 6) : line_no])
                        if not re.search(r"(max|limit|cap|<=|>=|<|>|overflow)", ctx, re.IGNORECASE):
                            emit("SA-MEM-001", line_no,
                                 f"Dynamic allocation `{name}({size_expr})` lacks a visible upper-bound check.",
                                 f"Supply oversized allocation count at `{rel}:{line_no}`.",
                                 review_category="manual_bound_check")
                if name in ("read", "pread") and len(args) >= 3:
                    ctx = "\n".join(lines[max(0, line_no - 8) : line_no])
                    size_tokens = args[2]
                    if len(size_tokens) == 1 and size_tokens[0].kind == "ident":
                        if not re.search(r"(sizeof|max|limit|cap|min|<=|<)", ctx, re.IGNORECASE):
                            emit("SA-MEM-001", line_no,
                                 f"`{name}()` uses variable length `{size_tokens[0].text}` without visible bound check.",
                                 f"Inspect buffer capacity vs `{size_tokens[0].text}` at `{rel}:{line_no}`.",
                                 review_category="manual_bound_check")

                # SA-LOG-001: sensitive identifier passed to log function
                if name in LOG_FUNCS:
                    for arg in args:
                        for t in arg:
                            if t.kind == "ident" and SENSITIVE_IDENT_RE.search(t.text):
                                emit("SA-LOG-001", line_no,
                                     f"Log call `{name}()` references potentially sensitive identifier `{t.text}`.",
                                     f"Inspect log output produced at `{rel}:{line_no}` for leaked secret values.",
                                     status_override="confirmed_finding")
                                break
        # Catch unchecked multiplication assigned to size-like variables: `unsigned total = a * b;`
        if tok.text == "=" and i >= 1 and tokens[i - 1].kind == "ident":
            lhs = tokens[i - 1].text
            if re.search(r"(size|total|bytes|len|alloc|count)", lhs, re.IGNORECASE):
                j = i + 1
                rhs: list[Token] = []
                while j < n and tokens[j].text != ";":
                    rhs.append(tokens[j])
                    j += 1
                if any(t.text == "*" for t in rhs) and any(t.kind == "ident" for t in rhs):
                    ctx = "\n".join(lines[max(0, tok.line - 5) : tok.line])
                    if not re.search(r"(overflow|max|limit|__builtin_mul_overflow)", ctx, re.IGNORECASE):
                        emit("SA-INT-001", tok.line,
                             f"Size calculation `{lhs}` multiplies variables without a visible overflow check.",
                             f"Provide values causing integer wraparound into `{lhs}` at `{rel}:{tok.line}`.",
                             review_category="integer_overflow_check")
        i += 1

    # Flush remaining scopes (file scope normally empty).
    while scope_fds:
        flush_scope(scope_fds.pop())

    return findings


def iter_source_files(target: Path, include_tests: bool) -> Iterable[Path]:
    if target.is_file():
        yield target
        return
    for p in sorted(target.rglob("*")):
        if not p.is_file() or p.suffix not in SOURCE_EXTS:
            continue
        rel_parts = set(p.relative_to(target).parts)
        if not include_tests and (rel_parts & SKIP_DIR_NAMES):
            continue
        yield p


def run_self_test() -> int:
    vuln_dir = AUDIT_DIR / "fixtures" / "vulnerable"
    safe_dir = AUDIT_DIR / "fixtures" / "safe"
    vuln_findings = []
    for f in iter_source_files(vuln_dir, include_tests=True):
        vuln_findings.extend(scan_file(f, AUDIT_DIR))
    detected_rules = {f["rule_id"] for f in vuln_findings}
    expected_rules = set(RULES.keys())
    missing_rules = sorted(expected_rules - detected_rules)

    safe_findings = []
    for f in iter_source_files(safe_dir, include_tests=True):
        safe_findings.extend(scan_file(f, AUDIT_DIR))
    unsuppressed_safe = [f for f in safe_findings if f["verification_status"] != "suppressed_documented"]

    ok = not missing_rules and not unsuppressed_safe
    print(f"[static_self_test] detected_rules={len(detected_rules)}/{len(expected_rules)} missing={missing_rules} safe_false_positives={len(unsuppressed_safe)}")
    if missing_rules:
        print(f"ERROR: vulnerable fixture missed rules: {missing_rules}", file=sys.stderr)
    if unsuppressed_safe:
        for f in unsuppressed_safe:
            print(f"ERROR: unexpected finding in safe fixture: {f['finding_id']} {f['vulnerability_description']}", file=sys.stderr)
    return 0 if ok else 1


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--target", type=Path, default=ROOT / "platform/adamz", help="Directory or file to scan")
    parser.add_argument("--out", type=Path, default=None, help="Output JSON report path")
    parser.add_argument("--include-tests", action="store_true", help="Also scan tests/ and fuzz/ directories")
    parser.add_argument("--self-test", action="store_true", help="Verify detector hits all planted bugs and skips safe fixtures")
    parser.add_argument("--fail-on-critical", action="store_true", help="Exit non-zero if any confirmed critical finding exists")
    args = parser.parse_args()

    if args.self_test:
        return run_self_test()

    target = args.target.resolve()
    if not target.exists():
        print(f"ERROR: target does not exist: {target}", file=sys.stderr)
        return 2

    files = list(iter_source_files(target, args.include_tests))
    all_findings: list[dict[str, str]] = []
    for path in files:
        all_findings.extend(scan_file(path, ROOT if str(target).startswith(str(ROOT)) else target.parent))

    confirmed_critical = sum(
        1 for f in all_findings if f["verification_status"] == "confirmed_finding" and f["severity"] == "critical"
    )
    confirmed_total = sum(1 for f in all_findings if f["verification_status"] == "confirmed_finding")
    needs_review = sum(1 for f in all_findings if f["verification_status"] == "needs_review")
    suppressed = sum(1 for f in all_findings if f["verification_status"] == "suppressed_documented")
    review_categories: dict[str, int] = {}
    for f in all_findings:
        if f["verification_status"] == "needs_review":
            cat = f.get("review_category", "general_review")
            review_categories[cat] = review_categories.get(cat, 0) + 1

    payload = {
        "auditor": "static_security_audit",
        "status": "fail_critical" if confirmed_critical > 0 else ("findings_present" if confirmed_total > 0 else "pass_with_review" if needs_review > 0 else "pass"),
        "scanned_files": len(files),
        "total_checks": len(all_findings),
        "confirmed_findings": confirmed_total,
        "confirmed_critical": confirmed_critical,
        "needs_review": needs_review,
        "needs_review_by_category": dict(sorted(review_categories.items())),
        "suppressed_documented": suppressed,
        "unverified": 0,
        "rules_checked": sorted(RULES.keys()),
        "limitations": [
            "Lightweight lexical/syntactic parser; does not perform full C++ preprocessor expansion, macro evaluation, or inter-procedural taint analysis.",
            "Template-wrapped RAII descriptors and helper wrappers outside the same block may produce needs_review items for SA-FD-001.",
        ],
        "findings": all_findings,
    }
    if args.out:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")

    print(
        f"[static_security_audit] files={len(files)} confirmed={confirmed_total} "
        f"critical={confirmed_critical} needs_review={needs_review} suppressed={suppressed}"
    )
    if args.fail_on_critical and confirmed_critical > 0:
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
