#!/usr/bin/env python3
"""Converte os logos de port/logos em imagens RGB565 (fundo preto) para a tela inicial.
Uso: python3 tools/make-logos.py   (precisa de Pillow e do Inkscape)"""
import pathlib, re, subprocess, tempfile
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parent.parent
DIR = ROOT / 'port/logos'

def render(svg, width):
    with tempfile.TemporaryDirectory(dir=ROOT / 'build') as t: # o Inkscape do snap nao ve /tmp
        a, b = pathlib.Path(t, 'a.svg'), pathlib.Path(t, 'a.png')
        a.write_text(svg)
        subprocess.run(['inkscape', str(a), '--export-type=png', f'--export-filename={b}', '-w', str(width)],
                       check=True, stderr=subprocess.DEVNULL)
        im = Image.open(b).convert('RGBA')
    im = im.crop(im.getchannel('A').getbbox())
    return Image.alpha_composite(Image.new('RGBA', im.size, (0, 0, 0, 255)), im).convert('RGB')

def emit(name, im, height):
    im = im.resize((round(im.width * height / im.height), height), Image.LANCZOS)
    px = [(r >> 3) << 11 | (g >> 2) << 5 | b >> 3 for r, g, b in zip(*[iter(im.tobytes())] * 3)]
    rows = '\n'.join('\t' + ','.join(f'0x{v:04X}' for v in px[i:i + 16]) + ',' for i in range(0, len(px), 16))
    print(name, im.size)
    return f'static const uint16_t {name}Pixels[] = {{\n{rows}\n}};\nstatic const BootLogo {name} = {{{im.width}, {im.height}, {name}Pixels}};\n\n'

msx = (DIR / 'MSX-Logo.svg').read_text()
msx = re.sub(r'<rect\b.*?/>', '', msx, flags=re.S)  # so as letras, sem o fundo
pi = (DIR / 'Raspberry_Pi_Logo.svg').read_text()
out = '// gerado por tools/make-logos.py a partir de port/logos (ver LEIAME.md la)\n'
out += emit('logoMSX', render(msx, 2048), 46) + emit('logoPi', render(pi, 1096), 80)
(ROOT / 'src/logos.inc').write_text(out)
