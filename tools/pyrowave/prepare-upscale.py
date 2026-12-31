#!/usr/bin/env python3
# ProsperoLight - Compile the optional 1080p to 2160p display shaders.
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
import struct
import subprocess
from pathlib import Path

root = Path(__file__).resolve().parents[2]
video = root / 'src/pyrowave/video'
out = root / 'build/upscale'
out.mkdir(parents=True, exist_ok=True)
base = (video/'yuv.frag').read_text()
prefix = base[:base.index('void main()')].replace(
    '#version 450', '#version 450\n#extension GL_GOOGLE_include_directive : require')
tail = base[base.index('    vec3 rest='):]
# Resolve the same calibrated picture and midpoint without the display-only
# tone curve, dither or overlay. Retain tone.w as the midpoint's depth flag.
resolve = base[:base.index('    vec3 rest=')] + '    if(outside) rgb=vec4(0,0,0,1);\n}\n'
mid = (prefix + (video.parent/'lsfg/display.glsl').read_text() +
       'void main() { rgb=vec4(clamp(midpoint(ivec2(gl_FragCoord.xy)),0.,1.),1.); }\n')
for name in ('linear', 'cas', 'easu', 'rcas', 'luma', 'resolve', 'mid', 'ls1', 'easu_final'):
    shader = out / (name+'.frag')
    code = prefix + (video/'upscale.glsl').read_text() + ('}\n' if name == 'easu' else tail)
    shader.write_text({'resolve': resolve, 'mid': mid}.get(name, code))
    spv = shader.with_suffix('.spv')
    subprocess.run(['glslangValidator', '-V', '-Os', '--target-env', 'vulkan1.3',
                    '-I'+str(root/'.deps'), '-D'+name.upper()+'=1',
                    str(shader), '-o', str(spv)], check=True)
    subprocess.run(['spirv-val', '--target-env', 'vulkan1.3', str(spv)], check=True)
    words = struct.iter_unpack('<I', spv.read_bytes())
    content = 'static constexpr uint32_t '+name+'_frag[] = {\n'
    content += ''.join(f'0x{x:08x},\n' for x, in words)+'};\n'
    inc = shader.with_suffix('.inc')
    if not inc.exists() or inc.read_text() != content:
        inc.write_text(content)
