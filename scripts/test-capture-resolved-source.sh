#!/usr/bin/env bash
set -euo pipefail
SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
TEMP_ROOT="$(mktemp -d)"
trap 'rm -rf "${TEMP_ROOT}"' EXIT
WORKSPACE="${TEMP_ROOT}/workspace"
PROJECT="${WORKSPACE}/external/example"
mkdir -p "${WORKSPACE}/.repo" "${PROJECT}" "${TEMP_ROOT}/bin"
git -C "${PROJECT}" init -q
git -C "${PROJECT}" config user.email test@example.invalid
git -C "${PROJECT}" config user.name "Adamz Test"
printf 'source\n' > "${PROJECT}/README"
git -C "${PROJECT}" add README
git -C "${PROJECT}" commit -qm fixture
REVISION="$(git -C "${PROJECT}" rev-parse HEAD)"
printf '%s\n' '0123456789abcdef0123456789abcdef01234567' > "${WORKSPACE}/.adamz-platform-source-revision"
cat > "${TEMP_ROOT}/bin/repo" <<'REPO'
#!/usr/bin/env bash
set -euo pipefail
[[ "$1" == manifest && "$2" == -r && "$3" == -o ]]
cat > "$4" <<XML
<?xml version="1.0" encoding="UTF-8"?>
<manifest><project name="example" path="external/example" remote="test" revision="${ADAMZ_TEST_REVISION}" /></manifest>
XML
REPO
chmod +x "${TEMP_ROOT}/bin/repo"
export PATH="${TEMP_ROOT}/bin:${PATH}"
export ADAMZ_TEST_REVISION="${REVISION}"
python3 "${SCRIPT_DIR}/capture-resolved-source.py" "${WORKSPACE}"
python3 - "${WORKSPACE}/.repo/adamz-resolved-manifest.xml" "${WORKSPACE}/.repo/adamz-source-lock.json" "${REVISION}" <<'PY'
import json, pathlib, sys
manifest = pathlib.Path(sys.argv[1])
lock_path = pathlib.Path(sys.argv[2])
assert manifest.is_file() and manifest.stat().st_size > 0
assert lock_path.is_file() and lock_path.stat().st_size > 0
lock = json.loads(lock_path.read_text(encoding="utf-8"))
assert lock["project_count"] == 1
assert lock["projects"][0]["revision"] == sys.argv[3]
assert lock["validation"]["every_checkout_head_matches_manifest"]
assert lock["release_approved"] is False
PY
if python3 "${SCRIPT_DIR}/capture-resolved-source.py" "${WORKSPACE}" >/dev/null 2>&1; then
  echo "ERROR: snapshot capture overwrote existing provenance." >&2
  exit 1
fi
echo "Resolved source snapshot tests: PASS"
