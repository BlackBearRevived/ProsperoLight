#!/usr/bin/env bash
# ps5-native-app-boilerplate - Linux/WSL host dependency installer.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Installs every host package the build, lint and tests need on Ubuntu/Debian,
# then the pinned Python packages of tools/requirements-build.txt and the
# Test Lab coordinator (tools/test-lab).
#
#   tools/install-host-dependencies.sh                 apt packages + .deps/python venv
#   tools/install-host-dependencies.sh --system-python apt packages + pip into python3 (CI)
#   tools/install-host-dependencies.sh --python-only   only the .deps/python venv
#   tools/install-host-dependencies.sh --print-packages
#
# The Makefile puts .deps/python/bin first on PATH when that venv exists, so no
# activation is needed. tools/doctor.sh checks the result without changing it.

set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
venv="$root/.deps/python"
requirements="$root/tools/requirements-build.txt"
mode=venv
install_apt=true

usage() {
    sed -n '10,13p' "${BASH_SOURCE[0]}" | sed 's/^# *//' >&2
    exit 2
}

for argument in "$@"; do
    case $argument in
        --system-python) mode=system ;;
        --python-only) install_apt=false ;;
        --print-packages) mode=print ;;
        -h | --help) usage ;;
        *) echo "unknown option: $argument" >&2; usage ;;
    esac
done

# Compiler, linker and lint: the pinned LLVM 18 toolchain.
packages=(clang-18 clang-format-18 clang-tidy-18 llvm-18-dev lld-18)
# Build orchestration, downloads and archives.
packages+=(make cmake ccache pkg-config git curl wget tar unzip python3 python3-pip python3-venv)
# Browser-fixture tests run their scene scripts with Node; they skip without it.
# A Node already on PATH (GitHub runners, nvm) is kept.
command -v node >/dev/null || packages+=(nodejs)
# PyroWave: Mesa RADV and its shader compilers (see docs/PYROWAVE.md).
packages+=(ninja-build bison flex libclang-18-dev libclang-cpp18-dev libclc-18-dev libclc-18
    libllvmspirvlib-18-dev spirv-tools glslang-tools)
# Host launcher checks with software OpenGL, and the box-art decoders they link.
packages+=(libegl-dev libgl-dev libgl1-mesa-dri libpng-dev libturbojpeg0-dev libwebp-dev)

have_apt_package() {
    apt-cache show "$1" >/dev/null 2>&1
}

if [[ $mode == print ]]; then
    printf '%s\n' "${packages[@]}"
    exit 0
fi

if $install_apt; then
    command -v apt-get >/dev/null || {
        echo "apt-get was not found. Install the equivalents of these packages:" >&2
        printf '  %s\n' "${packages[@]}" >&2
        exit 2
    }
    sudo=()
    ((EUID == 0)) || sudo=(sudo)
    "${sudo[@]}" apt-get update
    # Ubuntu 24.04 ships SPIRV-Tools.pc in spirv-tools; later releases move it
    # to spirv-tools-dev, without which Meson cannot find SPIRV-Tools.
    if have_apt_package spirv-tools-dev; then
        packages+=(spirv-tools-dev)
    fi
    "${sudo[@]}" env DEBIAN_FRONTEND=noninteractive apt-get install --yes "${packages[@]}"
fi

case $mode in
    system)
        python3 -m pip install -r "$requirements" "$root/tools/test-lab"
        ;;
    venv)
        if [[ ! -x $venv/bin/python ]]; then
            python3 -m venv "$venv"
        fi
        "$venv/bin/python" -m pip install --quiet --upgrade pip
        "$venv/bin/python" -m pip install --quiet -r "$requirements" "$root/tools/test-lab"
        echo "Python build packages installed in ${venv#"$root/"} (used by make automatically)."
        ;;
esac

echo "Host dependencies installed. Run 'make doctor' to check them."
