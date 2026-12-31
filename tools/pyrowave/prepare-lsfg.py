#!/usr/bin/env python3
# ProsperoLight - Build the opt-in LSFG adapter from the pinned Eden sources.
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Prepare the 2x performance chain. No Lossless DLL is needed at build time."""
import hashlib
from pathlib import Path
import re
import struct
import subprocess
import sys
import tarfile
import tempfile

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root/'tools'))
import deps

dep = next(x for x in deps.load_manifest()['dependencies'] if x['name'] == 'eden-lsfg')
if len(sys.argv) == 2 and sys.argv[1]:
    archive = Path(sys.argv[1])
else:
    subprocess.run([sys.executable, root/'tools/deps.py', 'fetch', 'eden-lsfg'], check=True)
    archive = deps.dep_path(dep)
if hashlib.sha256(archive.read_bytes()).hexdigest() != dep['sha256']:
    raise SystemExit("Wrong Eden archive")
dest = root / 'build/lsfg'
dest.mkdir(exist_ok=True, parents=True)


def emit(name, text):
    target = dest/name
    if not target.is_file() or target.read_text() != text:
        target.write_text(text)


names = 'common shaders mipmaps alpha beta gamma delta generate chain'.split()
expected = {f'renderer_vulkan/present/lsfg_{name}.{ext}' for name in names
            for ext in ('h', 'cpp') if (name, ext) != ('shaders', 'cpp')}
expected.update({'frame_gen/lossless_dll.h', 'frame_gen/lossless_dll.cpp',
                 'frame_gen/lsfg_translate.cpp'})
with tempfile.TemporaryDirectory(prefix='pl-lsfg-') as folder:
    video = Path(folder)/'src/video_core'
    prefix = f"mirror-{dep['version']}/src/video_core/"
    with tarfile.open(archive, mode='r|gz') as source:
        for entry in source:
            if entry.name.startswith(prefix) and entry.name[len(prefix):] in expected:
                name = entry.name[len(prefix):]
                if not entry.isfile():
                    raise ValueError(f"Expected an ordinary file for {name}")
                target = video/name
                target.parent.mkdir(exist_ok=True, parents=True)
                target.write_bytes(source.extractfile(entry).read())
                expected.remove(name)
    if expected:
        raise ValueError(f"Missing Eden sources {sorted(expected)}")
    deps.apply_patches(dep, Path(folder))

    def read(name):
        return re.sub(r'^#include ".*"|^#pragma once', '', (video/name).read_text(), flags=re.M)

    # Keep only the in-memory loader, omitting Eden's FS and disk cache.
    hdr = read('frame_gen/lossless_dll.h').split('[[nodiscard]] std::filesystem')[0]
    loader = read('frame_gen/lossless_dll.cpp')
    loader = (loader[:loader.index('[[nodiscard]] bool WriteShaderCache')] +
              loader[loader.index('[[nodiscard]] LosslessStatus ParseShaderSpans'):
                     loader.index('std::filesystem::path GetLosslessDllPath')])
    emit('modules.inc', hdr.replace('#include <filesystem>', '') + '}\n' +
        read('frame_gen/lsfg_translate.cpp') + loader + """
LosslessStatus decode(std::span<const u8> bytes, ShaderModules& out) {
    ResourceSpans resources;
    auto status = ParseShaderSpans(bytes, resources);
    return status == LosslessStatus::Ok ? TranslateAll(resources, out) : status;
}
}
""")

    def part(name, ext):
        return read('renderer_vulkan/present/lsfg_' + name + '.' + ext)
    chain = ''.join(part(n, 'h') for n in names)
    for name in names:
        if name == 'shaders':
            continue
        code = part(name, 'cpp')
        for token in ['DISPATCH_TILE_SHIFT', 'GroupCount', 'HalveExtent']:
            code = code.replace(token, name + '_' + token)
        chain += code
    emit('chain.inc', chain)

# Reuse the player's overlay and screen coordinates after interpolation.
shaders = root/'src/pyrowave/lsfg'
fragment = (root/'src/pyrowave/video/yuv.frag').read_text()
display = (fragment[:fragment.index('void main()')] +
           (shaders/'display.glsl').read_text() +
           'void main() {\n    rgb=vec4(clamp(midpoint(ivec2(gl_FragCoord.xy)),0.0,1.0),1.0);\n' +
           fragment[fragment.index('    vec3 rest='):fragment.index('    if(outside)')] +
           fragment[fragment.index('    if(hud.kind!=0u)'):])
emit('display.frag', display)
for name, path in (('midpoint_frag', dest/'display.frag'), ('scene_comp', shaders/'scene.comp')):
    output = dest/(path.stem + '.spv')
    subprocess.run(['glslangValidator', '-V', '--target-env', 'vulkan1.3',
                    '-o', output, path], check=True)
    words = struct.iter_unpack('<I', output.read_bytes())
    emit(path.stem+'.inc',
        'static constexpr uint32_t ' + name + '[]={' +
        ','.join(hex(x[0]) for x in words) + '};\n')
