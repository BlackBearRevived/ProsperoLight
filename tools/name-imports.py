#!/usr/bin/env python3
# ps5-native-app-boilerplate - ProsperoLight unresolved-import namer.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
"""Names the import slots of an "unresolved imports" log line (#82).

  name-imports.py ELF eboot+0x... [eboot+0x... ...]
  name-imports.py ELF --log prosperolight-launcher.log

ELF is the build's executable: build/llvm-pie.elf, build/eboot.elf, or the
ELF that "ps5-native-tool self --extract" takes out of a release's eboot.bin.
At start the app logs the import slots the PS5 left at 0: functions its system
software does not have, which crash when first called. The offsets count from
the app's first instruction, as the crash report's do.

build/eboot.elf and release ELFs name imports by NID; those are matched
against every sce* name in the sources.
"""
import base64
import hashlib
import pathlib
import re
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
NID_SUFFIX = bytes.fromhex('518D64A635DED8C1E6B039B1C3E55230')
# The layout puts 16 bytes of int3 before the first instruction
# (tooling/native/ps5-pie.ld), where __pl_text_start and the offsets begin.
TEXT_START = 0x10


def nid(name):
    digest = hashlib.sha1(name.encode() + NID_SUFFIX).digest()[:8]
    return base64.b64encode(digest[::-1], b'+-').decode()[:11]


def known_names():
    names = set()
    for folder in ('src', 'include', 'vendor', 'tools/pyrowave/patches'):
        for path in (ROOT / folder).rglob('*'):
            if path.suffix in ('.c', '.cpp', '.h', '.hpp', '.patch'):
                names.update(re.findall(r'\bsce[A-Z][A-Za-z0-9_]+', path.read_text(errors='ignore')))
    return {nid(name): name for name in names}


def imports(data):
    """vaddr of each import slot -> its symbol name."""
    phoff, = struct.unpack_from('<Q', data, 0x20)
    phnum, = struct.unpack_from('<H', data, 0x38)
    headers = [struct.unpack_from('<IIQQQQQQ', data, phoff + i * 56) for i in range(phnum)]

    def at(vaddr):
        for kind, _flags, offset, address, _paddr, size, _memsz, _align in headers:
            if kind == 1 and address <= vaddr < address + size:
                return vaddr - address + offset
        raise ValueError('address %#x is not in the file' % vaddr)

    dynamic = next(h for h in headers if h[0] == 2)
    tags = {}
    for i in range(0, dynamic[5], 16):
        tag, value = struct.unpack_from('<qQ', data, dynamic[2] + i)
        if tag == 0:
            break
        tags.setdefault(tag, value)
    strtab, symtab = at(tags[5]), at(tags[6])
    slots = {}
    for table, size in ((0x17, 2), (7, 8)):  # DT_JMPREL/DT_PLTRELSZ, DT_RELA/DT_RELASZ
        if table not in tags:
            continue
        start = at(tags[table])
        for i in range(0, tags[size], 24):
            offset, info, _addend = struct.unpack_from('<QQq', data, start + i)
            symbol = info >> 32
            if not symbol:
                continue
            name_at, = struct.unpack_from('<I', data, symtab + symbol * 24)
            end = data.index(b'\0', strtab + name_at)
            slots[offset] = data[strtab + name_at:end].decode()
    return slots


def main(argv):
    if len(argv) < 3:
        sys.exit(__doc__)
    data = pathlib.Path(argv[1]).read_bytes()
    words = argv[2:]
    if words[0] == '--log':
        text = pathlib.Path(words[1]).read_text(errors='ignore')
        words = re.findall(r'unresolved imports:.*', text)[-1:]
    offsets = [int(found, 16) for word in words for found in re.findall(r'eboot\+0x([0-9a-fA-F]+)', word)]
    if not offsets:
        sys.exit('no eboot+0x... offsets given')
    slots = imports(data)
    by_nid = known_names()
    for offset in offsets:
        name = slots.get(offset + TEXT_START)
        if name is None:
            print('eboot+%#x: not an import slot of this ELF (another build?)' % offset)
            continue
        if '#' in name:
            name = '%s (%s)' % (by_nid.get(name.split('#')[0], 'unknown name'), name)
        print('eboot+%#x: %s' % (offset, name))


if __name__ == '__main__':
    main(sys.argv)
