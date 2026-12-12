#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later

set -eu
cd "$(dirname "$0")/.."
build=build/sailfish-kernel
cmake -S . -B "$build" -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64 \
    -DCMAKE_CXX_COMPILER="${CXX:-aarch64-linux-gnu-g++}" \
    -DCMAKE_ASM_COMPILER="${CC:-aarch64-linux-gnu-gcc}" \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build "$build" --parallel "${JOBS:-6}"
