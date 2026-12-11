#!/usr/bin/env bash
# ps5-native-app-boilerplate - PacBrew dependency bootstrapper.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Places the PacBrew ports prefix pinned in deps.json (tools/deps.py extracts
# only its user/homebrew tree) and resolves selected pkg-config modules without
# modifying the host SDK.

set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
mode=${1:-}
[[ -n $mode ]] && shift

case "$mode" in
    --all|--list|--environment|--resolve) ;;
    *)
        echo "usage: tools/setup-pacbrew-dependencies.sh --all|--list|--environment|--resolve MODULE..." >&2
        exit 2
        ;;
esac

command -v python3 >/dev/null || {
    echo "missing required command for PacBrew: python3" >&2
    exit 2
}

modules=("$@")
if [[ $mode == --environment ]]; then
    modules=()
    if [[ -n ${PACBREW_PACKAGES:-} ]]; then
        read -r -a modules <<< "$PACBREW_PACKAGES"
    fi
    if [[ -z ${PACBREW_PACKAGES:-}${PACBREW_INCLUDE_PATHS:-}${PACBREW_STATIC_ARCHIVES:-} ]]; then
        echo "==> [pacbrew] No dependencies selected through Make variables" >&2
        exit 0
    fi
fi

for command in pkg-config tar; do
    command -v "$command" >/dev/null || {
        echo "missing required command for PacBrew: $command" >&2
        exit 2
    }
done

for module in "${modules[@]}"; do
    [[ $module =~ ^[A-Za-z0-9_.+-]+$ ]] || {
        echo "invalid PacBrew pkg-config module: $module" >&2
        exit 2
    }
done

# The first fetch downloads the complete prebuilt ports image (about 346 MB).
sysroot=$(python3 "$root/tools/deps.py" fetch --print pacbrew)
version=$(python3 "$root/tools/deps.py" get pacbrew version)
[[ -d $sysroot/user/homebrew/include && -d $sysroot/user/homebrew/lib ]] || {
    echo "PacBrew release has an unexpected sysroot layout: $sysroot" >&2
    exit 2
}

export PKG_CONFIG_DIR=
export PKG_CONFIG_SYSROOT_DIR="$sysroot"
export PKG_CONFIG_LIBDIR="$sysroot/user/homebrew/lib/pkgconfig"
export PKG_CONFIG_PATH="$sysroot/user/homebrew/libdata/pkgconfig"

case "$mode" in
    --all)
        printf '%s\n' "$sysroot"
        ;;
    --list)
        pkg-config --list-all | LC_ALL=C sort
        ;;
    --environment)
        if (( ${#modules[@]} > 0 )); then
            pkg-config --static --exists "${modules[@]}" || {
                echo "PacBrew does not provide every selected pkg-config module: ${modules[*]}" >&2
                exit 2
            }
        fi
        echo "==> [pacbrew] Declared dependencies are cached" >&2
        ;;
    --resolve)
        python3 - "$sysroot" "$version" "${modules[@]}" <<'PY'
import json, os, shlex, subprocess, sys

sysroot, version, *modules = sys.argv[1:]
try:
    if modules:
        subprocess.run(["pkg-config", "--static", "--exists", *modules], check=True)
        cflags = shlex.split(subprocess.check_output(
            ["pkg-config", "--static", "--cflags", *modules], text=True))
        raw_libs = shlex.split(subprocess.check_output(
            ["pkg-config", "--static", "--libs", *modules], text=True))
    else:
        cflags, raw_libs = [], []
except subprocess.CalledProcessError:
    raise SystemExit(f"PacBrew does not provide every selected pkg-config module: {' '.join(modules)}")

libs = []
for flag in raw_libs:
    # libwebp's Libs.private carries -D_THREAD_SAFE, which ld.lld rejects.
    if flag == "-pthread" or flag.startswith("-D"):
        if flag not in cflags:
            cflags.append(flag)
    elif flag.startswith("-Wl,"):
        libs.extend(part for part in flag[4:].split(",") if part)
    else:
        libs.append(flag)

print(json.dumps({"version": version, "root": sysroot,
                  "packages": modules, "cflags": cflags, "libs": libs}))
PY
        ;;
esac
