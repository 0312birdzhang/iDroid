#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later

# Ship fwprep for Linux arm64 with the same firmware preparation as Android.
set -eu
cd "$(dirname "$0")/.."
output="$PWD/build/sailfish-gpu"
mkdir -p "$output"
cd tools/fwprep
export GOOS=linux GOARCH=arm64 CGO_ENABLED=1
# Set CGO_CFLAGS/CGO_LDFLAGS when cross zlib is outside the compiler sysroot.
export CC="${CC:-aarch64-linux-gnu-gcc}"
sh ./with-apfs.sh build -trimpath -tags netgo,osusergo -ldflags '-s -w -linkmode external -extldflags -static' \
    -o "$output/fwprep" .

# Include the dependency notices with the binary RPM.
licenses="$output/fwprep-licenses"
mkdir -p "$licenses"
if [ -n "${ZLIB_LICENSE:-}" ]; then install -m644 "$ZLIB_LICENSE" "$licenses/zlib.txt"; fi
install -m644 "$(go env GOROOT)/LICENSE" "$licenses/Go.txt"
go list -deps -tags netgo,osusergo \
    -f '{{with .Module}}{{if not .Main}}{{.Path}} {{.Dir}}{{end}}{{end}}' . |
    sort -u | while read -r module module_dir; do
        [ -n "$module" ] || continue
        name="$(printf '%s' "$module" | tr / _)"
        for notice in "$module_dir"/LICENSE* "$module_dir"/COPYING* "$module_dir"/NOTICE*; do
            [ -f "$notice" ] || continue
            install -m644 "$notice" "$licenses/$name-$(basename "$notice").txt"
        done
    done
