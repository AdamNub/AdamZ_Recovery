#!/usr/bin/env bash
set -euo pipefail

MODE="host"
BUILD_TYPE="Debug"
BUILD_DIR="build/adamz-host"
LOG_DIR=""
JOBS=""
SKIP_TESTS=0
ENABLE_WERROR=0
DRY_RUN=0
ANDROID_TOP=""
SKIP_ENV_CHECK=0

REQUIRED_ANDROID_LIBS=(
    libadamz_core
    libadamz_rom_diagnostics_core
    libadamz_twrp_ui
)
REQUIRED_ANDROID_BINARIES=(
    adamz-rom-diagnostics
)
EXTERNAL_ANDROID_TARGETS=(
    libguitwrp
)

STAGE_LINES=()
FAILED_STAGE=""
FAILED_RC=0
FAILED_LOG=""
START_EPOCH="$(date +%s)"

usage() {
    cat <<'EOF'
Usage: scripts/build-platform.sh [options]

Configures, builds, tests, and validates Adamz Recovery platform outputs.

Options:
  --mode <host|validate|android-modules>
                              Build mode (default: host)
  --build-type <type>         CMake build type: Debug|Release|RelWithDebInfo (default: Debug)
  --build-dir <path>          Host build output directory (default: build/adamz-host)
  --log-dir <path>            Directory for phase build logs and summary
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
        --log-dir) [[ $# -ge 2 ]] || { echo "ERROR: --log-dir requires a value" >&2; exit 2; }; LOG_DIR="$2"; shift 2 ;;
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

if [[ -z "$LOG_DIR" ]]; then
    if [[ "$MODE" == "android-modules" && -n "$ANDROID_TOP" ]]; then
        LOG_DIR="$ANDROID_TOP/out/adamz-logs"
    else
        LOG_DIR="$BUILD_DIR/logs"
    fi
fi

print_summary() {
    local exit_code="$1"
    if (( DRY_RUN )); then
        return 0
    fi
    local elapsed=$(( $(date +%s) - START_EPOCH ))
    local status="PASS"
    if (( exit_code != 0 )); then
        status="FAIL"
    fi
    echo ""
    echo "=== Adamz Recovery build summary ($MODE): $status (${elapsed}s) ==="
    for line in "${STAGE_LINES[@]}"; do
        echo "  $line"
    done
    if (( exit_code != 0 )); then
        if [[ -n "$FAILED_STAGE" ]]; then
            echo "Failed stage: $FAILED_STAGE (exit code $FAILED_RC)" >&2
        fi
        if [[ -n "$FAILED_LOG" && -s "$FAILED_LOG" ]]; then
            echo "Log file: $FAILED_LOG" >&2
            echo "--- Key error lines ($FAILED_LOG) ---" >&2
            grep -nE '(^ERROR:|error:|FAILED:|ninja: build stopped|undefined reference|fatal error:)' "$FAILED_LOG" | tail -n 25 >&2 || true
            echo "--- Last 30 lines ($FAILED_LOG) ---" >&2
            tail -n 30 "$FAILED_LOG" >&2 || true
        fi
    fi
    if [[ -n "${GITHUB_STEP_SUMMARY:-}" ]]; then
        {
            echo "### Adamz Recovery build summary (\`$MODE\`): **$status** (${elapsed}s)"
            echo ""
            echo "| Stage | Status | Duration | Log |"
            echo "|---|---|---|---|"
            for line in "${STAGE_LINES[@]}"; do
                echo "$line"
            done
        } >> "$GITHUB_STEP_SUMMARY" || true
    fi
}

on_exit() {
    local rc=$?
    print_summary "$rc"
    exit "$rc"
}
trap on_exit EXIT

record_stage() {
    local label="$1"
    local status="$2"
    local dur="$3"
    local logfile="${4:-}"
    if [[ -n "${GITHUB_STEP_SUMMARY:-}" ]]; then
        STAGE_LINES+=("| $label | $status | ${dur}s | \`${logfile:-—}\` |")
    else
        STAGE_LINES+=("[$status] $label (${dur}s)${logfile:+ -> $logfile}")
    fi
}

run_stage() {
    local label="$1"
    local logfile="$2"
    shift 2
    if (( DRY_RUN )); then
        printf '[DRY-RUN] [%s] %s\n' "$label" "$*"
        return 0
    fi
    mkdir -p "$LOG_DIR"
    local t0 rc
    t0="$(date +%s)"
    echo ""
    echo "==> [$label] (log: $logfile)"
    set +e
    "$@" 2>&1 | tee "$logfile"
    rc="${PIPESTATUS[0]}"
    set -e
    local dur=$(( $(date +%s) - t0 ))
    if (( rc != 0 )); then
        FAILED_STAGE="$label"
        FAILED_RC="$rc"
        FAILED_LOG="$logfile"
        record_stage "$label" "FAIL" "$dur" "$logfile"
        exit "$rc"
    fi
    record_stage "$label" "PASS" "$dur" "$logfile"
}

run_cmd() {
    if (( DRY_RUN )); then
        printf '[DRY-RUN] %s\n' "$*"
    else
        "$@"
    fi
}

if [[ "$MODE" == "validate" ]]; then
    run_stage "validate-tree" "$LOG_DIR/validate-tree.log" \
        python3 "$ROOT_DIR/scripts/validate-adamz-tree.py"
    run_stage "list-soong-modules" "$LOG_DIR/soong-modules-summary.log" \
        python3 "$ROOT_DIR/scripts/list-soong-modules.py" \
            --root "$ROOT_DIR/platform/adamz" \
            --format summary \
            --require libadamz_core \
            --require libadamz_rom_diagnostics_core \
            --require libadamz_twrp_ui \
            --require adamz-rom-diagnostics
    run_stage "test-platform-manifest" "$LOG_DIR/test-platform-manifest.log" \
        python3 "$ROOT_DIR/scripts/test-platform-manifest.py"
    exit 0
fi

if [[ "$MODE" == "host" ]]; then
    if (( ! SKIP_ENV_CHECK )); then
        run_stage "check-env" "$LOG_DIR/check-env.log" \
            bash "$ROOT_DIR/scripts/check-build-env.sh" --mode host
    fi
    run_stage "validate-tree" "$LOG_DIR/validate-tree.log" \
        python3 "$ROOT_DIR/scripts/validate-adamz-tree.py"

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

    run_stage "cmake-configure" "$LOG_DIR/cmake-configure.log" \
        cmake "${CMAKE_ARGS[@]}"
    run_stage "cmake-build" "$LOG_DIR/cmake-build.log" \
        cmake --build "$BUILD_DIR" --parallel "$JOBS"
    if (( ! SKIP_TESTS )); then
        run_stage "ctest" "$LOG_DIR/ctest.log" \
            ctest --test-dir "$BUILD_DIR" --output-on-failure --parallel "$JOBS"
    else
        record_stage "ctest" "SKIP" "0" ""
    fi
    run_stage "verify-artifacts" "$LOG_DIR/verify-artifacts.log" \
        bash "$ROOT_DIR/scripts/verify-build-artifacts.sh" \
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
    run_stage "check-env" "$LOG_DIR/check-env.log" \
        bash "$ROOT_DIR/scripts/check-build-env.sh" --mode android --dir "$ANDROID_TOP"
fi
run_stage "validate-tree" "$LOG_DIR/validate-tree.log" \
    python3 "$ROOT_DIR/scripts/validate-adamz-tree.py"

PLATFORM_DIR="$ANDROID_TOP/platform/adamz"
if (( DRY_RUN )) && [[ ! -d "$PLATFORM_DIR" ]]; then
    PLATFORM_DIR="$ROOT_DIR/platform/adamz"
fi

mapfile -t test_modules < <(
    python3 "$ROOT_DIR/scripts/list-soong-modules.py" \
        --root "$PLATFORM_DIR" \
        --kind tests \
        --require libadamz_core \
        --require libadamz_rom_diagnostics_core \
        --require libadamz_twrp_ui \
        --require adamz-rom-diagnostics
)
if (( ${#test_modules[@]} == 0 )); then
    echo "ERROR: No cc_test modules discovered under $PLATFORM_DIR" >&2
    exit 1
fi

SOONG_TARGETS=(
    "${REQUIRED_ANDROID_LIBS[@]}"
    "${REQUIRED_ANDROID_BINARIES[@]}"
    "${EXTERNAL_ANDROID_TARGETS[@]}"
    "${test_modules[@]}"
)

if (( DRY_RUN )); then
    python3 "$ROOT_DIR/scripts/list-soong-modules.py" --root "$PLATFORM_DIR" --format summary
    echo "[DRY-RUN] [soong-build] source $ANDROID_TOP/build/envsetup.sh && lunch aosp_x86_64-eng && m -j$JOBS ${REQUIRED_ANDROID_LIBS[*]} ${REQUIRED_ANDROID_BINARIES[*]} ${EXTERNAL_ANDROID_TARGETS[*]} <${#test_modules[@]} cc_test modules>"
    echo "[DRY-RUN] [verify-artifacts] bash $ROOT_DIR/scripts/verify-build-artifacts.sh --mode android-soong --out-dir $ANDROID_TOP/out/soong/.intermediates --platform-dir $PLATFORM_DIR --manifest $LOG_DIR/adamz-soong-artifacts.sha256"
    exit 0
fi

mkdir -p "$LOG_DIR"
python3 "$ROOT_DIR/scripts/list-soong-modules.py" --root "$PLATFORM_DIR" --format summary | tee "$LOG_DIR/soong-modules-summary.log"
printf '%s\n' "${SOONG_TARGETS[@]}" > "$LOG_DIR/soong-targets.txt"
echo "Full target list written to: $LOG_DIR/soong-targets.txt (${#SOONG_TARGETS[@]} total targets)"

soong_build_log="$LOG_DIR/soong-build.log"
t0="$(date +%s)"
echo ""
echo "==> [soong-build] Building ${#REQUIRED_ANDROID_LIBS[@]} libs, ${#REQUIRED_ANDROID_BINARIES[@]} daemon binary, ${#EXTERNAL_ANDROID_TARGETS[@]} TWRP lib, ${#test_modules[@]} tests (log: $soong_build_log)"
set +e
(
    cd "$ANDROID_TOP"
    # Android envsetup.sh and the `m` wrapper function are incompatible with set -u (nounset).
    set +u
    # shellcheck disable=SC1091
    source build/envsetup.sh
    lunch aosp_x86_64-eng
    m -j"$JOBS" "${SOONG_TARGETS[@]}"
) 2>&1 | tee "$soong_build_log"
soong_rc="${PIPESTATUS[0]}"
set -e
soong_dur=$(( $(date +%s) - t0 ))
if (( soong_rc != 0 )); then
    FAILED_STAGE="soong-build"
    FAILED_RC="$soong_rc"
    FAILED_LOG="$soong_build_log"
    record_stage "soong-build" "FAIL" "$soong_dur" "$soong_build_log"
    exit "$soong_rc"
fi
record_stage "soong-build" "PASS" "$soong_dur" "$soong_build_log"

run_stage "verify-artifacts" "$LOG_DIR/verify-artifacts.log" \
    bash "$ROOT_DIR/scripts/verify-build-artifacts.sh" \
        --mode android-soong \
        --out-dir "$ANDROID_TOP/out/soong/.intermediates" \
        --platform-dir "$PLATFORM_DIR" \
        --manifest "$LOG_DIR/adamz-soong-artifacts.sha256"
