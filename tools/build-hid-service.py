#!/usr/bin/env python3
# ps5-native-app-boilerplate - Build ProsperoLight's pinned battery helper (ps5-hid-service).
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build and verify the pinned ps5-hid-service payload the package carries.

The app sends it to the console's payload loader when a stream starts, to read
the DualSense battery (an app process cannot). It links jansson and
libmicrohttpd from the pinned PacBrew sysroot.
"""

import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
# Placed by tools/setup-native-dependencies.sh from deps.json.
SERVICE = ROOT / ".deps/ps5-hid-service"
SDK = ROOT / ".deps/native/ps5-payload-sdk"
OUTPUT = ROOT / "build/hid-service"
ELF = OUTPUT / "ps5-hid-service.elf"
LIBRARIES = ["jansson", "libmicrohttpd"]

sys.path.insert(0, str(ROOT / "tools"))
from importlib import import_module  # noqa: E402

validate_loader_elf = import_module("validate-loader-elf").validate


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def pinned(name, field):
    manifest = json.loads((ROOT / "deps.json").read_text(encoding="utf-8"))
    return next(dep[field] for dep in manifest["dependencies"] if dep["name"] == name)


def build_inputs():
    """What the helper is built from; the same inputs give the same verified helper."""
    revision = subprocess.run(["git", "-C", str(SERVICE), "rev-parse", "HEAD"], check=True,
                              capture_output=True, text=True).stdout.strip()
    return {"revision": revision,
            "sdk": f"ps5-payload-sdk-{pinned('ps5-payload-sdk', 'version')}",
            "pacbrew": f"pacbrew-{pinned('pacbrew', 'version')}"}


def cached(inputs):
    """True when OUTPUT holds a helper built from these inputs and still intact."""
    try:
        recorded = json.loads((OUTPUT / "inputs.json").read_text())
        return recorded.pop("elf_sha256") == digest(ELF) and recorded == inputs
    except (OSError, ValueError, KeyError):
        return False


def library_flags():
    """Compiler and linker flags for the helper's libraries from the pinned PacBrew sysroot."""
    resolved = subprocess.run(
        ["bash", str(ROOT / "tools/setup-pacbrew-dependencies.sh"), "--resolve", *LIBRARIES],
        check=True, capture_output=True, text=True).stdout
    flags = json.loads(resolved)
    return " ".join(flags["cflags"]), " ".join(flags["libs"])


def main():
    inputs = build_inputs()
    if cached(inputs):
        print("Battery helper up to date")
        return
    (OUTPUT / "inputs.json").unlink(missing_ok=True)
    objects = OUTPUT / "obj"
    shutil.rmtree(objects, ignore_errors=True)
    cflags, libs = library_flags()
    # Loopback only and the service's default idle exit: the release configuration.
    subprocess.run(["make", "--no-print-directory", "-s", "-C", str(SERVICE),
                    f"PS5_PAYLOAD_SDK={SDK}", f"BUILD={objects}",
                    f"PS5_LIBRARY_CFLAGS={cflags}", f"PS5_LIBRARY_LIBS={libs}"], check=True)

    built = objects / "ps5-hid-service.elf"
    validate_loader_elf(built.read_bytes())
    shutil.copy2(built, ELF)
    inputs_record = dict(inputs, elf_sha256=digest(ELF))
    (OUTPUT / "inputs.json").write_text(json.dumps(inputs_record, sort_keys=True) + "\n")
    print(f"Battery helper built: {inputs['revision'][:12]} {inputs_record['elf_sha256']}")


if __name__ == "__main__":
    main()
