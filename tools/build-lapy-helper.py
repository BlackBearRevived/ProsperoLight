#!/usr/bin/env python3
# ps5-native-app-boilerplate - Build ProsperoLight's pinned one-host Lapy helper.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build and verify the pinned Lapy helper for ProsperoLight."""

import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess


ROOT = Path(__file__).resolve().parents[1]
TITLE = "PPSA99002"
# Placed by tools/setup-native-dependencies.sh from deps.json.
LAPY = ROOT / ".deps/ps5-lapy-bootstrap"
PS5LOG = ROOT / ".deps/lapy-ps5log"
SDK = ROOT / ".deps/native/ps5-payload-sdk"
SOURCE = LAPY / f"build/owned_root_helper-{TITLE}"
OUTPUT = ROOT / "build/lapy-owned-helper"


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def pinned(name, field):
    manifest = json.loads((ROOT / "deps.json").read_text(encoding="utf-8"))
    return next(dep[field] for dep in manifest["dependencies"] if dep["name"] == name)


def build_inputs():
    """What the helper is built from; the same inputs give the same verified helper."""
    revision = subprocess.run(["git", "-C", str(LAPY), "rev-parse", "HEAD"], check=True,
                              capture_output=True, text=True).stdout.strip()
    return {"revision": revision, "title": TITLE,
            "sdk": f"ps5-payload-sdk-{pinned('ps5-payload-sdk', 'version')}",
            "ps5log": f"ps5log-{pinned('ps5log', 'version')[:8]}",
            "protocol_sha256": digest(LAPY / "source/lapy_elevation_protocol.h")}


def cached(inputs):
    """True when OUTPUT holds a helper verified from these inputs and still intact."""
    try:
        if json.loads((OUTPUT / "inputs.json").read_text()) != inputs:
            return False
        manifest = json.loads((OUTPUT / "lapy-manifest.json").read_text())
        return (manifest.get("elf_sha256") == digest(OUTPUT / "lapy.elf")
                and manifest.get("protocol_sha256") == inputs["protocol_sha256"]
                and (OUTPUT / "LICENSE.Lapy").is_file())
    except (OSError, ValueError):
        return False


def main():
    inputs = build_inputs()
    if cached(inputs):
        print("Lapy helper up to date")
        return
    (OUTPUT / "inputs.json").unlink(missing_ok=True)
    environment = os.environ.copy()
    environment.update(PS5_PAYLOAD_SDK=str(SDK), LOGGING_CLIENT=str(PS5LOG))
    subprocess.run(["make", "owned-helper", f"TARGET_TITLE={TITLE}"], cwd=LAPY,
                   env=environment, check=True)

    elf = SOURCE / "lapy.elf"
    manifest_path = SOURCE / "lapy-manifest.json"
    manifest = json.loads(manifest_path.read_text())
    protocol = LAPY / "source/lapy_elevation_protocol.h"
    required = {
        "schema": "lapy-owned-build/1",
        "target_title": TITLE,
        "mode": "elf-helper",
        "max_requests": 1,
        "service": False,
        "require_client_result": False,
        "console_validated": False,
    }
    for key, expected in required.items():
        if manifest.get(key) != expected:
            raise RuntimeError(f"Lapy manifest {key}: {manifest.get(key)!r}, expected {expected!r}")
    if manifest.get("features") != ["root_layout_probe_retry"]:
        raise RuntimeError("Lapy helper lacks the required root-layout retry feature")
    if manifest.get("elf_sha256") != digest(elf):
        raise RuntimeError("Lapy helper differs from its upstream build manifest")
    if manifest.get("protocol_sha256") != digest(protocol):
        raise RuntimeError("Lapy protocol differs from its upstream build manifest")
    if elf.read_bytes()[:6] != b"\x7fELF\x02\x01":
        raise RuntimeError("Lapy helper is not a little-endian ELF64")

    OUTPUT.mkdir(parents=True, exist_ok=True)
    shutil.copy2(elf, OUTPUT / "lapy.elf")
    shutil.copy2(manifest_path, OUTPUT / "lapy-manifest.json")
    shutil.copy2(LAPY / "LICENSE", OUTPUT / "LICENSE.Lapy")
    (OUTPUT / "inputs.json").write_text(json.dumps(inputs, sort_keys=True) + "\n")
    print(f"Lapy helper verified: {manifest['build_id']} {manifest['elf_sha256']}")


if __name__ == "__main__":
    main()
