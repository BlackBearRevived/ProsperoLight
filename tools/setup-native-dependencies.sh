#!/usr/bin/env bash
# ps5-native-app-boilerplate - Linux/WSL native dependency bootstrapper.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Places the PS5 payload SDK, the zlib source, Lapy and its logging header from
# deps.json (tools/deps.py fetches and verifies them) and builds static zlib.

set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
deps="$root/tools/deps.py"
cache="$root/.deps/native"
zlib_directory="$cache/zlib"
zlib_root="$zlib_directory/root"
zlib_stamp="$zlib_root/.source-sha256"
skip_sdk=false

case "$#:${1:-}" in
    0:|1:--zlib-source) ;;
    1:--skip-sdk) skip_sdk=true ;;
    *) echo "usage: tools/setup-native-dependencies.sh [--skip-sdk | --zlib-source]" >&2; exit 2 ;;
esac

command -v python3 >/dev/null || { echo "missing required command: python3" >&2; exit 2; }
zlib_archive=$(python3 "$deps" fetch --print zlib)
if [[ ${1:-} == --zlib-source ]]; then
    printf '%s\n' "$zlib_archive"
    exit 0
fi

for command in git unzip tar make; do
    command -v "$command" >/dev/null || {
        echo "missing required command: $command" >&2
        exit 2
    }
done
compiler=$(command -v clang-18 || command -v clang || true)
archiver=$(command -v llvm-ar-18 || command -v llvm-ar || command -v ar || true)
ranlib=$(command -v llvm-ranlib-18 || command -v llvm-ranlib || command -v ranlib || true)
[[ -n $compiler && -n $archiver && -n $ranlib ]] || {
    echo "clang, an archive tool, and ranlib are required to build zlib" >&2
    exit 2
}

sdk=""
if ! $skip_sdk; then
    # Lapy builds with the same pinned SDK and its pinned logging header, and the
    # battery helper (ps5-hid-service) with the same SDK.
    mapfile -t placed < <(python3 "$deps" fetch --print ps5-payload-sdk ps5-lapy-bootstrap ps5log \
        ps5-hid-service)
    sdk=${placed[0]}
    [[ -x "$sdk/bin/prospero-lld" && -d "$sdk/target/include" ]] || {
        echo "the pinned PS5 payload SDK is incomplete: $sdk" >&2
        exit 2
    }
fi

mkdir -p "$zlib_directory"
# Several targets of a parallel make run this script at once; one builds zlib.
if command -v flock >/dev/null; then
    exec {lock}>"$zlib_directory/.build.lock"
    flock "$lock"
fi
zlib_hash=$(python3 "$deps" get zlib sha256)
zlib_library=$(find "$zlib_root" -type f -name libz.a -print -quit 2>/dev/null || true)
if [[ -z $zlib_library || ! -f $zlib_root/usr/include/zlib.h ||
    ! -f $zlib_stamp || $(<"$zlib_stamp") != "$zlib_hash" ]]; then
    echo "==> [deps] Building pinned zlib from ${zlib_archive##*/}" >&2
    zlib_source=$(mktemp -d "$zlib_directory/.source.XXXXXX")
    trap 'rm -rf -- "$zlib_source"' EXIT
    rm -rf -- "$zlib_root"
    tar -xzf "$zlib_archive" -C "$zlib_source" --strip-components=1
    mkdir -p "$zlib_root"
    jobs=${BUILD_JOBS:-$(nproc 2>/dev/null || printf '2')}
    (
        cd "$zlib_source"
        CC="$compiler" AR="$archiver" RANLIB="$ranlib" ./configure --static --prefix=/usr
        make -j "$jobs" CC="$compiler" AR="$archiver" RANLIB="$ranlib"
        make DESTDIR="$zlib_root" install
    ) >"$zlib_directory/build.log"
    printf '%s\n' "$zlib_hash" >"$zlib_stamp"
    zlib_library=$(find "$zlib_root" -type f -name libz.a -print -quit 2>/dev/null || true)
fi
if [[ -z $zlib_library ]]; then
    echo "the pinned native zlib archive was not found after compilation" >&2
    exit 2
fi

printf 'SDK_ROOT=%s\nZLIB_INCLUDE=%s\nZLIB_ARCHIVE=%s\n' \
    "$sdk" "$zlib_root/usr/include" "$zlib_library"
