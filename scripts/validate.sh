#!/bin/sh
# Run from any directory. No install, GUI launch, or system changes.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root"
for kind in debug release; do
    CC=gcc meson setup "build-$kind" --buildtype="$kind" --wipe
    meson compile -C "build-$kind"
    meson test -C "build-$kind" --print-errorlogs
done
if command -v clang >/dev/null 2>&1; then
    CC=clang meson setup build-clang --buildtype=debug --wipe
    meson test -C build-clang --print-errorlogs
fi
for sanitizer in address undefined; do
    CC=gcc meson setup "build-$sanitizer" --buildtype=debug --wipe -Db_sanitize="$sanitizer" -Db_lundef=false
    meson test -C "build-$sanitizer" --print-errorlogs
done
