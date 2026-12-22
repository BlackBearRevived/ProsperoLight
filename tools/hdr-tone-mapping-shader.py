#!/usr/bin/env python3
# ps5-native-app-boilerplate - Puts the tone mapping block into the native HDR pixel shader.
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Assembles tools/hdr-tone-mapping.s and writes it into
assets/private/pixel.text.p010-passthrough.bin, then updates SHA256SUMS.

After the YCbCr matrix that shader branched over 1532 bytes of unused SDR/gamut
conversion straight to its export. The block takes the place of that branch and
of the first unused bytes, and ends with the same branch. Nothing else changes:
not the shader's size, inputs, registers or header.

--check only compares. Needs llvm-mc with the amdgcn target.
"""
import argparse
import hashlib
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SHADER = ROOT / 'assets/private/pixel.text.p010-passthrough.bin'
SUMS = ROOT / 'assets/private/SHA256SUMS'
START, EXPORT = 0x120, 0x720


def assembler():
    for name in ['llvm-mc', *(f'llvm-mc-{v}' for v in range(30, 14, -1))]:
        path = shutil.which(name)
        if path and 'amdgcn' in subprocess.run([path, '--version'], capture_output=True,
                                                text=True).stdout:
            return path
    return None


def block(tool):
    listing = subprocess.run(
        [tool, '-triple=amdgcn', '-mcpu=gfx1013', '-mattr=+wavefrontsize64,-wavefrontsize32',
         '-show-encoding', str(ROOT / 'tools/hdr-tone-mapping.s')],
        check=True, capture_output=True, text=True).stdout
    code = b''.join(bytes(int(b, 16) for b in found.split(','))
                    for found in re.findall(r'encoding: \[([^\]]+)\]', listing))
    branch = START + len(code)
    words = (EXPORT - branch - 4) // 4
    if not code or words < 0:
        raise SystemExit('the block does not fit')
    return code + struct.pack('<I', 0xbf820000 | words)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true')
    arguments = parser.parse_args()
    tool = assembler()
    if not tool:
        raise SystemExit('llvm-mc with the amdgcn target is required')
    old = SHADER.read_bytes()
    code = block(tool)
    new = old[:START] + code + old[START + len(code):]
    if arguments.check:
        if new != old:
            sys.exit('pixel.text.p010-passthrough.bin does not match hdr-tone-mapping.s')
        return
    SHADER.write_bytes(new)
    digest = hashlib.sha256(new).hexdigest()
    SUMS.write_text(re.sub(r'^[0-9a-f]{64}(?=  ' + re.escape(SHADER.name) + '$)', digest,
                           SUMS.read_text(), flags=re.M), newline='\n')
    print(f'{len(code)} bytes at {START:#x}; {digest}')


if __name__ == '__main__':
    main()
