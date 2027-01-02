#!/usr/bin/env bash
set -euo pipefail

MODE=""
BUILD_DIR=""
OUT_DIR=""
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
        --image) [[ $# -ge 2 ]] || { echo "ERROR: --image requires a value" >&2; exit 2; }; IMAGE_PATH="$2"; shift 2 ;;
        --max-bytes) [[ $# -ge 2 ]] || { echo "ERROR: --max-bytes requires a value" >&2; exit 2; }; MAX_BYTES="$2"; shift 2 ;;
        --manifest) [[ $# -ge 2 ]] || { echo "ERROR: --manifest requires a value" >&2; exit 2; }; MANIFEST_PATH="$2"; shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "ERROR: unknown argument: $1" >&2; usage >&2; exit 2 ;;
    esac
done

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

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
        echo "ERROR: Host artifact validation failed ($MISSING missing test binaries)." >&2
        exit 1
    fi

    if [[ -n "$MANIFEST_PATH" ]]; then
        : > "$MANIFEST_PATH"
        for item in "${ARTIFACTS[@]}"; do
            sha256_file "$item" >> "$MANIFEST_PATH"
        done
    fi
    echo "Host artifact validation: OK (${#ARTIFACTS[@]} artifacts verified, lib=$(file_size "$LIB_PATH") bytes)"
    exit 0
fi

if [[ "$MODE" == "android-soong" ]]; then
    [[ -n "$OUT_DIR" && -d "$OUT_DIR" ]] || { echo "ERROR: valid --out-dir is required for android-soong mode" >&2; exit 2; }
    for required in libadamz_core.a libadamz_twrp_ui.a libguitwrp.a; do
        match="$(find "$OUT_DIR" -type f -name "$required" -size +0c -print -quit || true)"
        if [[ -z "$match" ]]; then
            echo "ERROR: Missing non-empty Soong artifact: $required under $OUT_DIR" >&2
            exit 1
        fi
        echo "[OK] $required -> $match"
    done
    test_match="$(find "$OUT_DIR" -type f -name 'adamz_*_tests' -size +0c -print -quit || true)"
    if [[ -z "$test_match" ]]; then
        echo "ERROR: No compiled adamz_*_tests artifacts found under $OUT_DIR" >&2
        exit 1
    fi
    echo "Android Soong artifact validation: OK"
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
        printf '%s\n' "$SUM" > "$MANIFEST_PATH"
    fi
    echo "Android image validation: OK ($SIZE bytes, max $MAX_BYTES)"
    echo "SHA-256: $SUM"
    exit 0
fi

echo "ERROR: invalid or missing --mode (expected host, android-soong, or android-image)" >&2
usage >&2
exit 2
