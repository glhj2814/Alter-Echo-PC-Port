"""image_symbols.py <out folder>: image_symbols.h and an empty hook_exports.h as sdk/tools/recomp writes them, from
config/game.toml and the XDK's layout alone. Enough to compile the port's own code without the game (PORT_CHECK in
CMakeLists.txt), not to link it."""
import pathlib, sys, tomllib

root = pathlib.Path(__file__).resolve().parents[2]
out = pathlib.Path(sys.argv[1])
game = tomllib.loads((root / 'config/game.toml').read_text(encoding='utf-8'))
xbe = game['xbe']
layout = tomllib.loads((root / f'sdk/xdk/{xbe["xdk"]}/layout.toml').read_text(encoding='utf-8'))
part = lambda name: {**layout.get(name, {}), **game.get(name, {})}

path = pathlib.PurePosixPath(xbe['path'])
lines = ['#pragma once', f'#define IMAGE_XBE "{path.name}"', f'#define IMAGE_ASSETS "{path.parent.name}"']
absent = 0
for name, va in sorted(part('symbols').items()):
    lines += [f'#define SYM_{name} {va or 0xFFFF0000 + absent:08X}', f'#define HAS_{name} {int(va != 0)}']
    absent += not va
for name, va in sorted(part('data').items()):
    lines += [f'#define SYM_{name} {va:08X}', f'#define HAS_{name} {int(va != 0)}']
lines += [f'#define XDK_{name} 0x{v:X}' for name, v in sorted(part('layout').items())]
if abi := part('abi'):
    lines.append('#define IMAGE_ABI(X)' + ''.join(f' \\\n\tX({", ".join([n, *at])})' for n, at in sorted(abi.items())))
out.mkdir(parents=True, exist_ok=True)
(out / 'image_symbols.h').write_text('\n'.join(lines) + '\n', newline='\n')
(out / 'hook_exports.h').write_text('#pragma once\n', newline='\n')
