"""build_rt_shaders.py [dxc.exe]: sdk/runtime/gpu/raytracing.hlsl into raytracing_dxil.h beside it.
Run it after a change to the HLSL, with the DXC the build fetched (dxil.dll beside it signs the code)."""
import pathlib, subprocess, sys, tempfile

root = pathlib.Path(__file__).resolve().parents[2]
gpu = root / 'sdk/runtime/gpu'
dxc = sys.argv[1] if len(sys.argv) > 1 else root / 'out/build/release/_deps/dxc-src/bin/x64/dxc.exe'
out = ['// Made from raytracing.hlsl by tools/scripts/build_rt_shaders.py: do not edit', '#pragma once', '#include <cstdint>',
       '', 'namespace gpu {']
with tempfile.TemporaryDirectory(dir=gpu) as d:
    for name in ('trace', 'blur', 'finish', 'glows', 'gather', 'soften', 'mark', 'cast', 'compose', 'sort'):
        f = pathlib.Path(d) / name
        subprocess.run([str(dxc), '-nologo', '-T', 'cs_6_5', '-E', name, '-O3', '-Qstrip_debug', '-Qstrip_reflect', '-WX',
                        '-Fo', str(f), str(gpu / 'raytracing.hlsl')], check=True)
        b = f.read_bytes()
        assert b[4:20] != bytes(16), 'not signed: dxil.dll is missing beside dxc.exe'
        b += bytes(-len(b) % 4)
        words = [f'0x{int.from_bytes(b[i:i + 4], "little"):08X},' for i in range(0, len(b), 4)]
        out.append(f'constexpr uint32_t kRt{name.title()}Dxil[] = {{')
        out += ['    ' + ' '.join(words[i:i + 10]) for i in range(0, len(words), 10)]
        out.append('};')
out += ['}  // namespace gpu', '']
(gpu / 'raytracing_dxil.h').write_text('\n'.join(out), newline='\n')
