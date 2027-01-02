#!/usr/bin/env bash
set -euo pipefail

MODE="host"
BUILD_TYPE="Debug"
BUILD_DIR="build/adamz-host"
JOBS=""
SKIP_TESTS=0
ENABLE_WERROR=0
DRY_RUN=0
ANDROID_TOP=""
SKIP_ENV_CHECK=0

usage() {
    cat <<'EOF'
Usage: scripts/build-platform.sh [options]

Configures, builds, tests, and validates Adamz Recovery platform outputs.

Options:
  --mode <host|validate|android-modules>
                              Build mode (default: host)
  --build-type <type>         CMake build type: Debug|Release|RelWithDebInfo (default: Debug)
  --build-dir <path>          Host build output directory (default: build/adamz-host)
  --jobs <n>                  Parallel build jobs (default: nproc or 2)
  --werror                    Enable -Wall -Wextra -Werror for host builds
  --skip-tests                Skip running CTest in host mode
  --skip-env-check            Skip check-build-env.sh preflight
  --android-top <path>        Android/TWRP workspace root (required for android-modules)
  --dry-run                   Print planned commands without executing builds
  -h, --help                  Show this help
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --mode) [[ $# -ge 2 ]] || { echo "ERROR: --mode requires a value" >&2; exit 2; }; MODE="$2"; shift 2 ;;
        --build-type) [[ $# -ge 2 ]] || { echo "ERROR: --build-type requires a value" >&2; exit 2; }; BUILD_TYPE="$2"; shift 2 ;;
        --build-dir) [[ $# -ge 2 ]] || { echo "ERROR: --build-dir requires a value" >&2; exit 2; }; BUILD_DIR="$2"; shift 2 ;;
        --jobs) [[ $# -ge 2 ]] || { echo "ERROR: --jobs requires a value" >&2; exit 2; }; JOBS="$2"; shift 2 ;;
        --werror) ENABLE_WERROR=1; shift ;;
        --skip-tests) SKIP_TESTS=1; shift ;;
        --skip-env-check) SKIP_ENV_CHECK=1; shift ;;
        --android-top) [[ $# -ge 2 ]] || { echo "ERROR: --android-top requires a value" >&2; exit 2; }; ANDROID_TOP="$2"; shift 2 ;;
        --dry-run) DRY_RUN=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "ERROR: unknown argument: $1" >&2; usage >&2; exit 2 ;;
    esac
done

case "$MODE" in
    host|validate|android-modules) ;;
    *) echo "ERROR: invalid --mode '$MODE'" >&2; exit 2 ;;
esac
case "$BUILD_TYPE" in
    Debug|Release|RelWithDebInfo|MinSizeRel) ;;
    *) echo "ERROR: invalid --build-type '$BUILD_TYPE'" >&2; exit 2 ;;
esac

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
if [[ -z "$JOBS" ]]; then
    if command -v nproc >/dev/null 2>&1; then
        JOBS="$(nproc)"
    else
        JOBS=2
    fi
fi
if ! [[ "$JOBS" =~ ^[1-9][0-9]*$ ]]; then
    echo "ERROR: --jobs must be a positive integer" >&2
    exit 2
fi

run_cmd() {
    if (( DRY_RUN )); then
        printf '[DRY-RUN] %s\n' "$*"
    else
        "$@"
    fi
}

if [[ "$MODE" == "validate" ]]; then
    run_cmd python3 "$ROOT_DIR/scripts/validate-adamz-tree.py"
    run_cmd python3 "$ROOT_DIR/scripts/test-platform-manifest.py"
    exit 0
fi

if [[ "$MODE" == "host" ]]; then
    if (( ! SKIP_ENV_CHECK )); then
        if (( DRY_RUN )); then
            printf '[DRY-RUN] bash %s/scripts/check-build-env.sh --mode host\n' "$ROOT_DIR"
        else
            bash "$ROOT_DIR/scripts/check-build-env.sh" --mode host
        fi
    fi
    run_cmd python3 "$ROOT_DIR/scripts/validate-adamz-tree.py"

    CMAKE_ARGS=(
        -S "$ROOT_DIR"
        -B "$BUILD_DIR"
        "-DCMAKE_BUILD_TYPE=$BUILD_TYPE"
        "-DADAMZ_BUILD_TESTS=ON"
        "-DADAMZ_BUILD_FUZZERS=OFF"
    )
    if (( ENABLE_WERROR )); then
        CMAKE_ARGS+=("-DADAMZ_ENABLE_WERROR=ON")
    fi

    run_cmd cmake "${CMAKE_ARGS[@]}"
    run_cmd cmake --build "$BUILD_DIR" --parallel "$JOBS"
    if (( ! SKIP_TESTS )); then
        run_cmd ctest --test-dir "$BUILD_DIR" --output-on-failure --parallel "$JOBS"
    fi
    run_cmd bash "$ROOT_DIR/scripts/verify-build-artifacts.sh" \
        --mode host --build-dir "$BUILD_DIR" \
        --manifest "$BUILD_DIR/adamz-artifacts.sha256"
    exit 0
fi

# android-modules mode
if [[ -z "$ANDROID_TOP" ]]; then
    echo "ERROR: --android-top <path> is required for --mode android-modules" >&2
    exit 2
fi
if (( ! DRY_RUN )) && [[ ! -f "$ANDROID_TOP/build/envsetup.sh" ]]; then
    echo "ERROR: $ANDROID_TOP does not look like an Android workspace (missing build/envsetup.sh)" >&2
    exit 1
fi
if (( ! SKIP_ENV_CHECK )); then
    run_cmd bash "$ROOT_DIR/scripts/check-build-env.sh" --mode android --dir "$ANDROID_TOP"
fi
run_cmd python3 "$ROOT_DIR/scripts/validate-adamz-tree.py"

if (( DRY_RUN )); then
    echo "[DRY-RUN] source $ANDROID_TOP/build/envsetup.sh && lunch aosp_x86_64-eng && m -j$JOBS libadamz_core libadamz_twrp_ui libguitwrp <adamz_*_tests>"
    echo "[DRY-RUN] bash $ROOT_DIR/scripts/verify-build-artifacts.sh --mode android-soong --out-dir $ANDROID_TOP/out/soong/.intermediates"
    exit 0
fi

(
    cd "$ANDROID_TOP"
    # Android envsetup.sh is incompatible with set -u (nounset).
    set +u
    # shellcheck disable=SC1091
    source build/envsetup.sh
    lunch aosp_x86_64-eng
    mapfile -t test_modules < <(
        grep -oE 'name: "adamz_[A-Za-z0-9_]*_tests"' platform/adamz/Android.bp \
            | cut -d '"' -f 2 | sort -u
    )
    if (( ${#test_modules[@]} == 0 )); then
        echo "ERROR: No adamz_*_tests targets found in platform/adamz/Android.bp" >&2
        exit 1
    fi
    m -j"$JOBS" libadamz_core libadamz_twrp_ui libguitwrp "${test_modules[@]}"
)
bash "$ROOT_DIR/scripts/verify-build-artifacts.sh" \
    --mode android-soong --out-dir "$ANDROID_TOP/out/soong/.intermediates"
