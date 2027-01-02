#!/usr/bin/env bash
set -euo pipefail

MODE="host"
TARGET_DIR=""
MIN_DISK_GIB=""

usage() {
    cat <<'EOF'
Usage: scripts/check-build-env.sh [options]

Checks required tools, compiler availability, disk space, and memory for
building Adamz Recovery. Never installs packages automatically.

Options:
  --mode <host|android>   Validation mode (default: host)
  --dir <path>            Directory to check free disk space on (default: repo root)
  --min-disk-gib <n>      Override minimum free disk space in GiB
  -h, --help              Show this help
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --mode)
            [[ $# -ge 2 ]] || { echo "ERROR: --mode requires an argument" >&2; exit 2; }
            MODE="$2"; shift 2 ;;
        --dir)
            [[ $# -ge 2 ]] || { echo "ERROR: --dir requires an argument" >&2; exit 2; }
            TARGET_DIR="$2"; shift 2 ;;
        --min-disk-gib)
            [[ $# -ge 2 ]] || { echo "ERROR: --min-disk-gib requires an argument" >&2; exit 2; }
            MIN_DISK_GIB="$2"; shift 2 ;;
        -h|--help)
            usage; exit 0 ;;
        *)
            echo "ERROR: unknown argument: $1" >&2; usage >&2; exit 2 ;;
    esac
done

case "$MODE" in
    host|android) ;;
    *) echo "ERROR: invalid --mode '$MODE' (expected host or android)" >&2; exit 2 ;;
esac

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CHECK_DIR="${TARGET_DIR:-$ROOT_DIR}"
if [[ ! -d "$CHECK_DIR" ]]; then
    CHECK_DIR="$(dirname "$CHECK_DIR")"
fi
if [[ -z "$MIN_DISK_GIB" ]]; then
    if [[ "$MODE" == "android" ]]; then MIN_DISK_GIB=60; else MIN_DISK_GIB=1; fi
fi
if ! [[ "$MIN_DISK_GIB" =~ ^[0-9]+$ ]]; then
    echo "ERROR: --min-disk-gib must be a non-negative integer" >&2
    exit 2
fi

MISSING=0
WARNINGS=0

report_ok() { printf '[OK]      %s\n' "$1"; }
report_warn() { printf '[WARN]    %s\n' "$1"; WARNINGS=$((WARNINGS + 1)); }
report_missing() { printf '[MISSING] %s\n' "$1"; MISSING=$((MISSING + 1)); }

check_cmd() {
    local cmd="$1"
    local hint="$2"
    if command -v "$cmd" >/dev/null 2>&1; then
        local ver
        ver="$("$cmd" --version 2>&1 | head -n 1 || true)"
        report_ok "$cmd (${ver:-found})"
    else
        report_missing "$cmd — install hint: $hint"
    fi
}

echo "=== Adamz Recovery build environment check (mode: $MODE) ==="
echo "Host OS/arch: $(uname -s) $(uname -m)"

check_cmd git "sudo apt-get install -y git   (Termux: pkg install git)"
check_cmd python3 "sudo apt-get install -y python3   (Termux: pkg install python)"

if command -v g++ >/dev/null 2>&1; then
    report_ok "g++ ($(g++ --version | head -n 1))"
elif command -v clang++ >/dev/null 2>&1; then
    report_ok "clang++ ($(clang++ --version | head -n 1))"
else
    report_missing "C++17 compiler (g++ or clang++) — install hint: sudo apt-get install -y g++ clang"
fi

if [[ "$MODE" == "host" ]]; then
    check_cmd cmake "sudo apt-get install -y cmake   (Termux: pkg install cmake)"
    check_cmd ctest "installed with cmake (sudo apt-get install -y cmake)"
    if command -v ninja >/dev/null 2>&1; then
        report_ok "ninja ($(ninja --version | head -n 1))"
    elif command -v make >/dev/null 2>&1; then
        report_ok "make ($(make --version | head -n 1))"
    else
        report_missing "build generator (make or ninja) — install hint: sudo apt-get install -y make ninja-build"
    fi
else
    check_cmd bash "sudo apt-get install -y bash"
    check_cmd curl "sudo apt-get install -y curl"
    check_cmd repo "sudo apt-get install -y repo ca-certificates"
    if command -v java >/dev/null 2>&1; then
        report_ok "java ($(java -version 2>&1 | head -n 1))"
    else
        report_warn "java not found (Android 12.1 Soong uses prebuilt JDK, but verify host compatibility)"
    fi
    if [[ "$(uname -s)" != "Linux" ]]; then
        report_warn "Android recovery builds are supported on Linux x86_64 hosts (detected: $(uname -s) $(uname -m))"
    fi
fi

# Check free disk space.
if avail_kib="$(df -Pk "$CHECK_DIR" 2>/dev/null | awk 'NR==2 {print $4}')"; then
    avail_gib=$((avail_kib / 1024 / 1024))
    if (( avail_gib >= MIN_DISK_GIB )); then
        report_ok "disk space on $CHECK_DIR: ${avail_gib} GiB free (required >= ${MIN_DISK_GIB} GiB)"
    else
        report_missing "disk space on $CHECK_DIR: ${avail_gib} GiB free (required >= ${MIN_DISK_GIB} GiB)"
    fi
else
    report_warn "could not determine free disk space for $CHECK_DIR"
fi

# Check memory availability (Linux /proc/meminfo).
if [[ -r /proc/meminfo ]]; then
    mem_kib="$(awk '/^MemTotal:/ {print $2}' /proc/meminfo)"
    mem_gib=$((mem_kib / 1024 / 1024))
    if [[ "$MODE" == "android" && "$mem_gib" -lt 16 ]]; then
        report_warn "system RAM: ${mem_gib} GiB (Android/Soong builds recommend >= 16 GiB RAM + swap)"
    else
        report_ok "system RAM: ${mem_gib} GiB"
    fi
fi

echo "Summary: $MISSING missing/failed, $WARNINGS warning(s)"
if (( MISSING > 0 )); then
    echo "ERROR: Build environment validation failed. Fix the [MISSING] items above and retry." >&2
    exit 1
fi
echo "Build environment validation: OK"
