#!/usr/bin/env bash
set -euo pipefail

MODE=""
BUILD_DIR=""
OUT_DIR=""
PLATFORM_DIR=""
IMAGE_PATH=""
MAX_BYTES=134217728  # 128 MiB default recovery partition ceiling.
MANIFEST_PATH=""

usage() {
    cat <<'EOF'
Usage: scripts/verify-build-artifacts.sh --mode <host|android-soong|android-image> [options]

Validates expected build outputs, checks size/magic invariants, and writes
optional SHA-256 provenance manifests.

Options:
  --mode <mode>          host | android-soong | android-image (required)
  --build-dir <path>     Host CMake build directory (for --mode host)
  --out-dir <path>       Soong intermediates directory (for --mode android-soong)
  --platform-dir <path>  Path to platform/adamz for Android.bp discovery (default: repo platform/adamz)
  --image <path>         Path to recovery.img (for --mode android-image)
  --max-bytes <n>        Max allowed recovery image size in bytes (default: 134217728)
  --manifest <path>      Write SHA-256 checksum manifest to <path>
  -h, --help             Show this help
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --mode) [[ $# -ge 2 ]] || { echo "ERROR: --mode requires a value" >&2; exit 2; }; MODE="$2"; shift 2 ;;
        --build-dir) [[ $# -ge 2 ]] || { echo "ERROR: --build-dir requires a value" >&2; exit 2; }; BUILD_DIR="$2"; shift 2 ;;
        --out-dir) [[ $# -ge 2 ]] || { echo "ERROR: --out-dir requires a value" >&2; exit 2; }; OUT_DIR="$2"; shift 2 ;;
        --platform-dir) [[ $# -ge 2 ]] || { echo "ERROR: --platform-dir requires a value" >&2; exit 2; }; PLATFORM_DIR="$2"; shift 2 ;;
        --image) [[ $# -ge 2 ]] || { echo "ERROR: --image requires a value" >&2; exit 2; }; IMAGE_PATH="$2"; shift 2 ;;
        --max-bytes) [[ $# -ge 2 ]] || { echo "ERROR: --max-bytes requires a value" >&2; exit 2; }; MAX_BYTES="$2"; shift 2 ;;
        --manifest) [[ $# -ge 2 ]] || { echo "ERROR: --manifest requires a value" >&2; exit 2; }; MANIFEST_PATH="$2"; shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "ERROR: unknown argument: $1" >&2; usage >&2; exit 2 ;;
    esac
done

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
if [[ -z "$PLATFORM_DIR" ]]; then
    PLATFORM_DIR="$ROOT_DIR/platform/adamz"
fi

sha256_file() {
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum "$1"
    else
        python3 -c 'import hashlib,sys; p=sys.argv[1]; print(hashlib.sha256(open(p,"rb").read()).hexdigest()+"  "+p)' "$1"
    fi
}

file_size() {
    python3 -c 'import os,sys; print(os.path.getsize(sys.argv[1]))' "$1"
}

check_expected_host_library() {
    local dir="$1"
    local found=""
    for candidate in "$dir/libadamz_core.a" "$dir/platform/adamz/core/libadamz_core.a"; do
        if [[ -s "$candidate" ]]; then
            found="$candidate"
            break
        fi
    done
    if [[ -z "$found" ]]; then
        echo "ERROR: Expected non-empty libadamz_core.a not found under $dir" >&2
        exit 1
    fi
    echo "$found"
}

find_host_test_bin() {
    local dir="$1"
    local name="$2"
    for candidate in "$dir/$name" "$dir/platform/adamz/core/$name"; do
        if [[ -x "$candidate" && -f "$candidate" ]]; then
            echo "$candidate"
            return 0
        fi
    done
    return 1
}

write_manifest() {
    local manifest="$1"
    shift
    mkdir -p "$(dirname "$manifest")"
    : > "$manifest"
    for item in "$@"; do
        sha256_file "$item" >> "$manifest"
    done
}

if [[ "$MODE" == "host" ]]; then
    [[ -n "$BUILD_DIR" && -d "$BUILD_DIR" ]] || { echo "ERROR: valid --build-dir is required for host mode" >&2; exit 2; }
    ARTIFACTS=()
    LIB_PATH="$(check_expected_host_library "$BUILD_DIR")"
    ARTIFACTS+=("$LIB_PATH")

    mapfile -t expected_tests < <(
        grep -oE 'add_executable\((adamz_[A-Za-z0-9_]+)' "$ROOT_DIR/platform/adamz/core/CMakeLists.txt" \
            | sed 's/^add_executable(//' \
            | grep -v '^adamz_liblp_decoder_fuzzer$' \
            | sort -u
    )
    MISSING=0
    for target in "${expected_tests[@]}"; do
        if bin="$(find_host_test_bin "$BUILD_DIR" "$target")"; then
            ARTIFACTS+=("$bin")
        else
            echo "ERROR: Missing expected host test executable: $target" >&2
            MISSING=$((MISSING + 1))
        fi
    done
    if (( MISSING > 0 )); then
        echo "ERROR: Host artifact validation failed ($MISSING/${#expected_tests[@]} missing test binaries)." >&2
        exit 1
    fi

    if [[ -n "$MANIFEST_PATH" ]]; then
        write_manifest "$MANIFEST_PATH" "${ARTIFACTS[@]}"
    fi
    echo "Host artifact validation: OK (${#ARTIFACTS[@]} artifacts verified: 1 library, ${#expected_tests[@]} tests, lib=$(file_size "$LIB_PATH") bytes)"
    exit 0
fi

if [[ "$MODE" == "android-soong" ]]; then
    [[ -n "$OUT_DIR" && -d "$OUT_DIR" ]] || { echo "ERROR: valid --out-dir is required for android-soong mode" >&2; exit 2; }
    [[ -d "$PLATFORM_DIR" ]] || { echo "ERROR: valid --platform-dir is required for android-soong mode" >&2; exit 2; }

    # Index non-empty files once so verification stays fast even on huge Soong trees.
    INDEX_FILE="$(mktemp "${TMPDIR:-/tmp}/adamz-soong-index-XXXXXX")"
    trap 'rm -f "$INDEX_FILE"' EXIT
    python3 - "$OUT_DIR" "$INDEX_FILE" <<'PY'
import os, sys
out_dir, index_path = sys.argv[1], sys.argv[2]
found = {}
for root, _, files in os.walk(out_dir):
    for name in files:
        if name in found:
            continue
        full = os.path.join(root, name)
        try:
            if os.path.isfile(full) and os.path.getsize(full) > 0:
                found[name] = full
        except OSError:
            pass
with open(index_path, "w", encoding="utf-8") as fh:
    for name, full in sorted(found.items()):
        fh.write(f"{name}\t{full}\n")
PY

    mapfile -t expected_tests < <(
        python3 "$ROOT_DIR/scripts/list-soong-modules.py" \
            --root "$PLATFORM_DIR" \
            --kind tests \
            --require libadamz_core \
            --require libadamz_rom_diagnostics_core \
            --require libadamz_twrp_ui \
            --require adamz-rom-diagnostics
    )

    REQUIRED_LIBS=(
        libadamz_core.a
        libadamz_rom_diagnostics_core.a
        libadamz_twrp_ui.a
        libguitwrp.a
    )
    REQUIRED_BINARIES=(
        adamz-rom-diagnostics
    )

    lookup_artifact() {
        local wanted="$1"
        awk -F'\t' -v target="$wanted" '$1 == target { print $2; exit }' "$INDEX_FILE"
    }

    ARTIFACTS=()
    MISSING_LIBS=()
    MISSING_BINS=()
    MISSING_TESTS=()

    for required in "${REQUIRED_LIBS[@]}"; do
        match="$(lookup_artifact "$required")"
        if [[ -n "$match" ]]; then
            echo "[OK]   library: $required -> $match"
            ARTIFACTS+=("$match")
        else
            echo "[MISS] library: $required" >&2
            MISSING_LIBS+=("$required")
        fi
    done

    for required in "${REQUIRED_BINARIES[@]}"; do
        match="$(lookup_artifact "$required")"
        if [[ -n "$match" ]]; then
            echo "[OK]   daemon:  $required -> $match"
            ARTIFACTS+=("$match")
        else
            echo "[MISS] daemon:  $required" >&2
            MISSING_BINS+=("$required")
        fi
    done

    tests_found=0
    for test_mod in "${expected_tests[@]}"; do
        match="$(lookup_artifact "$test_mod")"
        if [[ -n "$match" ]]; then
            ARTIFACTS+=("$match")
            tests_found=$((tests_found + 1))
        else
            echo "[MISS] test:    $test_mod" >&2
            MISSING_TESTS+=("$test_mod")
        fi
    done
    echo "[INFO] tests verified: $tests_found/${#expected_tests[@]}"

    TOTAL_MISSING=$(( ${#MISSING_LIBS[@]} + ${#MISSING_BINS[@]} + ${#MISSING_TESTS[@]} ))
    if (( TOTAL_MISSING > 0 )); then
        echo "ERROR: Android Soong artifact validation failed ($TOTAL_MISSING missing: libs=${#MISSING_LIBS[@]}, daemon=${#MISSING_BINS[@]}, tests=${#MISSING_TESTS[@]})." >&2
        exit 1
    fi

    if [[ -n "$MANIFEST_PATH" ]]; then
        write_manifest "$MANIFEST_PATH" "${ARTIFACTS[@]}"
    fi
    echo "Android Soong artifact validation: OK (${#REQUIRED_LIBS[@]} libraries, ${#REQUIRED_BINARIES[@]} daemon binary, $tests_found/${#expected_tests[@]} tests)"
    exit 0
fi

if [[ "$MODE" == "android-image" ]]; then
    [[ -n "$IMAGE_PATH" && -f "$IMAGE_PATH" ]] || { echo "ERROR: valid --image path is required for android-image mode" >&2; exit 2; }
    if ! [[ "$MAX_BYTES" =~ ^[1-9][0-9]*$ ]]; then
        echo "ERROR: --max-bytes must be a positive integer" >&2
        exit 2
    fi
    SIZE="$(file_size "$IMAGE_PATH")"
    if (( SIZE == 0 )); then
        echo "ERROR: Recovery image is empty: $IMAGE_PATH" >&2
        exit 1
    fi
    if (( SIZE > MAX_BYTES )); then
        echo "ERROR: Recovery image ($SIZE bytes) exceeds max limit ($MAX_BYTES bytes)" >&2
        exit 1
    fi
    MAGIC_OK="$(python3 -c 'import sys; d=open(sys.argv[1],"rb").read(8); print("1" if d==b"ANDROID!" else "0")' "$IMAGE_PATH")"
    if [[ "$MAGIC_OK" != "1" ]]; then
        echo "ERROR: Recovery image missing ANDROID! boot header magic: $IMAGE_PATH" >&2
        exit 1
    fi
    SUM="$(sha256_file "$IMAGE_PATH")"
    if [[ -n "$MANIFEST_PATH" ]]; then
        mkdir -p "$(dirname "$MANIFEST_PATH")"
        printf '%s\n' "$SUM" > "$MANIFEST_PATH"
    fi
    echo "Android image validation: OK ($SIZE bytes, max $MAX_BYTES)"
    echo "SHA-256: $SUM"
    exit 0
fi

echo "ERROR: invalid or missing --mode (expected host, android-soong, or android-image)" >&2
usage >&2
exit 2
