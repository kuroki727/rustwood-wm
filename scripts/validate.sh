#!/bin/sh
# No installation, GUI, DRM backend or changes outside the repository.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root"
mkdir -p local/validation
logs=$(mktemp -d "$root/local/validation/run-XXXXXX")
result=0
build_and_test() {
    compiler=$1
    build=$2
    kind=$3
    sanitizer=$4
    if CC="$compiler" meson setup "$build" --buildtype="$kind" --wipe -Db_sanitize="$sanitizer" >"$logs/$build-setup.log" 2>&1 &&
       meson compile -C "$build" >"$logs/$build-compile.log" 2>&1; then
        if meson test -C "$build" --print-errorlogs >"$logs/$build-test.log" 2>&1; then
            printf '%s: PASS (inspect test log for environment SKIP results)\n' "$build"
        else
            printf '%s: TEST FAILED\n' "$build"
            result=1
        fi
    else
        printf '%s: BUILD FAILED\n' "$build"
        result=1
    fi
}
build_and_test gcc build-debug debug none
build_and_test gcc build-release release none
if command -v clang >/dev/null 2>&1; then
    build_and_test clang build-clang debug none
fi
build_and_test gcc build-address debug address
build_and_test gcc build-undefined debug undefined
build_and_test gcc build-leak debug leak
printf 'Full logs: %s\n' "$logs"
exit "$result"
