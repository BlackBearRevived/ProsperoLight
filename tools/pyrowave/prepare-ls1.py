#!/usr/bin/env python3
# ProsperoLight - Prepare a personal LS1 Vulkan cache outside the build.
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Translate only the supported Steam build. Never distribute the output."""
import argparse
import hashlib
from pathlib import Path
import shutil
import struct
import subprocess

import pefile

DLL = "626b196d799606cd4250b7b29e04228692ab70cf56a5d1bbb56d748c8219f0eb"
CACHE = "e504afce7a7da7bb6df48bde69c09d65bc206027470fe18339b3eb7a197451c5"


def translate(data, image_format):
    result = subprocess.run(["vkd3d-compiler", "-x", "dxbc-tpf", "-b", "spirv-binary"],
                            input=data, capture_output=True, check=True)
    words = list(struct.unpack(f"<{len(result.stdout)//4}I", result.stdout))
    # Specify the write-only UAV's actual format, avoiding formatless writes.
    pos = 5
    changed = 0
    while pos < len(words):
        count, opcode = divmod(words[pos], 65536)
        if not count or pos + count > len(words):
            raise ValueError("Invalid SPIR-V instruction")
        if opcode == 17 and words[pos+1] == 56:  # OpCapability StorageImageWriteWithoutFormat
            words[pos+1] = 49  # StorageImageExtendedFormats
        if opcode == 25 and count == 9 and words[pos+7:pos+9] == [2, 0]:
            words[pos+8] = image_format
            changed += 1
        pos += count
    if changed != 1:
        raise ValueError("Unexpected storage image layout")
    code = struct.pack(f"<{len(words)}I", *words)
    subprocess.run(["spirv-val", "--target-env", "vulkan1.3", "-"], input=code, check=True)
    return struct.pack("<I", len(code)//4) + code


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dll", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    if Path(__file__).resolve().parents[2] in args.output.resolve().parents:
        parser.error("Store your private cache outside the checkout")
    if args.output.exists():
        parser.error(f"{args.output} already exists. Remove it or choose another name.")
    for tool in ("vkd3d-compiler", "spirv-val"):
        if not shutil.which(tool):
            parser.error(f"{tool} was not found on PATH")
    data = args.dll.read_bytes()
    if hashlib.sha256(data).hexdigest() != DLL:
        parser.error("Expected Lossless.dll 3.2.2.0")
    pe = pefile.PE(data=data)
    table = next(r for r in pe.DIRECTORY_ENTRY_RESOURCE.entries if r.id == 10)
    resources = {r.id: r.directory.entries[0].data.struct for r in table.directory.entries}
    blob = bytearray()
    # MAKO's LS1 contract: five performance kernels, reconstruction, five
    # three-stage quality networks. R8_SNORM features, RGBA8 elsewhere.
    for key in range(141, 162):
        item = resources[key]
        feature = key < 146 or (key >= 147 and (key-147) % 3 == 2)
        blob += translate(pe.get_data(item.OffsetToData, item.Size), 20 if feature else 4)
    fingerprint = hashlib.sha256(blob).hexdigest()
    print(len(blob), fingerprint)
    if fingerprint != CACHE:
        parser.error("Unsupported translator output. Use vkd3d-compiler 1.19.")
    with args.output.open("xb") as target:
        target.write(blob)


if __name__ == "__main__":
    main()
