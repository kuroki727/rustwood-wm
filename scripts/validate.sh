#!/bin/sh
# No installation, GUI, DRM backend or changes outside the repository.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root"
mkdir -p local/validation
logs=$(mktemp -d "$root/local/validation/run-XXXXXX")
printf 'Validation logs: %s\n' "$logs"
result=0
show_failure() {
    printf '\n%s: %s FAILED\nLog: %s\n' "$build" "$1" "$2"
    if [ "$1" = TEST ]; then
        printf 'Meson journal: %s/%s/meson-logs/testlog.txt\n' "$root" "$build"
    fi
    # Meson --print-errorlogs includes the assertion, signal and child stderr.
    cat "$2"
    result=1
}
build_and_test() {
    compiler=$1
    build=$2
    kind=$3
    sanitizer=$4
    printf '\nChecking %s (%s, %s)\n' "$build" "$compiler" "$sanitizer"
    if ! CC="$compiler" meson setup "$build" --buildtype="$kind" --wipe -Db_sanitize="$sanitizer" >"$logs/$build-setup.log" 2>&1; then
        show_failure SETUP "$logs/$build-setup.log"
        return
    fi
    if ! meson compile -C "$build" >"$logs/$build-compile.log" 2>&1; then
        show_failure BUILD "$logs/$build-compile.log"
        return
    fi
    if meson test -C "$build" --print-errorlogs >"$logs/$build-test.log" 2>&1; then
        # Show OK/SKIP counts; a blocked client regression is never called passed.
        tail -n 9 "$logs/$build-test.log"
    else
        show_failure TEST "$logs/$build-test.log"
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
printf '\nFull logs: %s\n' "$logs"
exit "$result"
