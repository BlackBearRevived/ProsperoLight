#!/usr/bin/env bash
# ps5-native-app-boilerplate - Portable Linux/WSL prerequisite checker.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Reports required and optional host tools without downloading or changing them.

set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
failed=0

required() {
    local command=$1
    local purpose=$2
    if command -v "$command" >/dev/null; then
        printf '[OK] %-18s %s\n' "$command" "$purpose"
    else
        printf '[MISSING] %-13s %s\n' "$command" "$purpose"
        failed=1
    fi
}

optional() {
    local command=$1
    local purpose=$2
    if command -v "$command" >/dev/null; then
        printf '[OK] %-18s %s\n' "$command" "$purpose"
    else
        printf '[OPTIONAL] %-12s %s\n' "$command" "$purpose"
    fi
}

required_pkg_config() {
    local module=$1
    local purpose=$2
    if command -v pkg-config >/dev/null && pkg-config --exists "$module"; then
        printf '[OK] %-18s %s (%s)\n' "$module" "$purpose" "$(pkg-config --modversion "$module")"
    else
        printf '[MISSING] %-13s %s (pkg-config module)\n' "$module" "$purpose"
        failed=1
    fi
}

required_file() {
    local label=$1
    local purpose=$2
    local path=$3
    if [[ -e $path ]]; then
        printf '[OK] %-18s %s\n' "$label" "$purpose"
    else
        printf '[MISSING] %-13s %s (%s)\n' "$label" "$purpose" "$path"
        failed=1
    fi
}

required_python_modules() {
    local purpose=$1
    shift
    local module
    for module in "$@"; do
        if python3 -c "import $module" >/dev/null 2>&1; then
            printf '[OK] %-18s %s\n' "py:$module" "$purpose"
        else
            printf '[MISSING] %-13s %s (Python module)\n' "py:$module" "$purpose"
            failed=1
        fi
    done
}

required_meson() {
    local version
    if ! version=$(meson --version 2>/dev/null); then
        printf '[MISSING] %-13s %s\n' 'meson' 'PyroWave RADV build (>= 1.4)'
        failed=1
    elif python3 -c 'import sys; v=tuple(map(int, sys.argv[1].split(".")[:2])); sys.exit(v < (1, 4))' \
        "$version" 2>/dev/null; then
        printf '[OK] %-18s %s (%s)\n' 'meson' 'PyroWave RADV build' "$version"
    else
        printf '[MISSING] %-13s %s (found %s)\n' 'meson' 'PyroWave RADV build needs >= 1.4' "$version"
        failed=1
    fi
}

required_one_of() {
    local label=$1
    local purpose=$2
    shift 2
    local candidate
    for candidate in "$@"; do
        if command -v "$candidate" >/dev/null; then
            printf '[OK] %-18s %s (%s)\n' "$label" "$purpose" "$candidate"
            return
        fi
    done
    printf '[MISSING] %-13s %s\n' "$label" "$purpose"
    failed=1
}

# The Makefile runs with the repository's Python environment first on PATH.
if [[ -x $root/.deps/python/bin/python3 ]]; then
    PATH="$root/.deps/python/bin:$PATH"
fi

printf 'Host: %s\n' "$(uname -srm)"
if grep -qi microsoft /proc/version 2>/dev/null; then
    echo 'Environment: WSL'
else
    echo 'Environment: Linux'
fi

required bash 'build orchestration'
required make 'primary build entry point'
required python3 'metadata, tests, and packaging helpers'
required clang-18 'pinned native target compilation'
required llvm-config-18 'shared SDK/app LLVM selection (llvm-18-dev)'
required ld.lld-18 'pinned native linker'
required_one_of clang++ 'C++ host and target compilation' clang++-18 clang++
required_one_of clang-format 'format validation' clang-format-18 clang-format
required_one_of clang-tidy 'static analysis' clang-tidy-18 clang-tidy
required_one_of llvm-ar 'static archive creation' llvm-ar-18 llvm-ar ar
required_one_of llvm-ranlib 'static archive indexing' llvm-ranlib-18 llvm-ranlib ranlib
required wget 'pinned dependency downloads'
required unzip 'public SDK extraction'
required tar 'zlib source extraction'
required sha256sum 'download and runtime verification'
required git 'source and optional dependency checkout'
required pkg-config 'PacBrew and Mesa dependency resolution'
required cmake 'dependency builds'

# PyroWave: Mesa RADV and its shader compilers (docs/PYROWAVE.md).
required_meson
required ninja 'PyroWave RADV build'
required bison 'Mesa parser generation'
required flex 'Mesa lexer generation'
required glslangValidator 'Vulkan shader compilation (glslang-tools)'
required_file clang-dev 'Clang development headers (libclang-18-dev)' \
    /usr/lib/llvm-18/include/clang/Basic/Version.h
required_pkg_config SPIRV-Tools 'SPIR-V optimizer for Mesa'
required_pkg_config LLVMSPIRVLib 'LLVM/SPIR-V translator for Mesa'
required_pkg_config libclc 'OpenCL C library for Mesa'
required_python_modules 'Mesa and Mbed TLS code generation' mako yaml packaging jinja2 jsonschema

# Host launcher checks with software OpenGL, and the box-art decoders.
required_pkg_config egl 'host launcher rendering'
required_pkg_config gl 'host launcher rendering'
required_pkg_config libpng 'host box-art decoding'
required_pkg_config libturbojpeg 'host box-art decoding'
required_pkg_config libwebp 'host box-art decoding'
required_python_modules 'Test Lab coordinator tests (tools/test-lab)' fastapi typer uvicorn httpx aiohttp

optional ccache 'compiler cache (used by default when installed; USE_CCACHE=0 turns it off)'
optional curl 'FTP deployment'
optional node 'browser-fixture tests (skipped without it)'
optional ffmpeg 'presentation-audio preparation'

if [[ -f $root/sce_sys/param.json ]]; then
    printf '[OK] %-18s %s\n' 'param.json' 'application metadata found'
else
    printf '[MISSING] %-13s %s\n' 'param.json' 'sce_sys/param.json was not found'
    failed=1
fi

if [[ -x $root/.deps/native/ps5-payload-sdk/bin/prospero-lld ]]; then
    printf '[CACHED] %-14s %s\n' 'PS5 SDK' '.deps/native/ps5-payload-sdk'
else
    printf '[GENERATED] %-11s %s\n' 'PS5 SDK' 'make will fetch the pinned public SDK'
fi
if [[ -f $root/runtime/libc.prx ]]; then
    printf '[CACHED] %-14s %s\n' 'libc.prx' 'generated runtime found'
else
    printf '[GENERATED] %-11s %s\n' 'libc.prx' 'make will generate and verify it'
fi

if ((failed)); then
    echo 'One or more required tools are missing. Run tools/install-host-dependencies.sh' >&2
    echo '(make host-deps) or see docs/GETTING_STARTED.md.' >&2
    exit 1
fi
echo 'Required Linux/WSL build prerequisites are available.'
