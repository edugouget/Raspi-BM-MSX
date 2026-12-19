#!/usr/bin/env python3
"""Converte os logos de port/logos em imagens RGB565 (fundo preto) para a tela inicial.
Uso: python3 tools/make-logos.py   (precisa de Pillow e do Inkscape)"""
import pathlib, re, subprocess, tempfile
from PIL import Image, ImageChops

ROOT = pathlib.Path(__file__).resolve().parent.parent
DIR = ROOT / 'port/logos'
BOXES = [(17, 109), (133, 226), (265, 357), (417, 517)]  # caixas pretas em MSX-geracoes.png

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

def openmsx(height):
    """Pinguim (com transparencia, do codigo do openMSX) e o texto recortado do topo do site."""
    bird = Image.open(DIR / 'openMSX-pinguim.png').convert('RGBA')
    bird = bird.crop(bird.getchannel('A').getbbox())
    bird = bird.resize((round(bird.width * height / bird.height), height), Image.LANCZOS)
    # o texto e branco sobre um fundo cinza (ate 185); abaixo da linha vermelha nao ha texto
    text = Image.open(DIR / 'openMSX-site.png').convert('RGB').crop((88, 16, 368, 72))
    text = ImageChops.darker(ImageChops.darker(text.getchannel(0), text.getchannel(1)), text.getchannel(2))
    text = text.point(lambda v: max(0, min(255, (v - 185) * 255 // 65)))
    text = text.crop(text.getbbox())
    k = height / 83  # o pinguim tem 83 pontos de altura no site
    text = text.resize((round(text.width * k), round(text.height * k)), Image.LANCZOS)
    im = Image.new('RGBA', (bird.width + round(18 * k) + text.width, height), (0, 0, 0, 255))
    im.alpha_composite(bird)
    im.paste((255, 255, 255, 255), (bird.width + round(18 * k), round(12 * k)), text)
    return im.convert('RGB')

def generations():
    """MSX, MSX2, MSX2+ e turbo R em branco: fora das caixas pretas, inverte."""
    im = Image.open(DIR / 'MSX-geracoes.png').convert('L').crop((0, 231, 533, 269))
    out = ImageChops.invert(im)
    for x0, x1 in BOXES:
        out.paste(0, (x0 - 2, 0, x1 + 2, im.height))
        out.paste(im.crop((x0 + 2, 2, x1 - 2, im.height - 2)), (x0 + 2, 2))
    out = out.point(lambda v: max(0, min(255, (v - 24) * 255 // 208)))
    return out.crop(out.getbbox()).convert('RGB')

msx = (DIR / 'MSX-Logo.svg').read_text()
msx = re.sub(r'<rect\b.*?/>', '', msx, flags=re.S)  # so as letras, sem o fundo
pi = (DIR / 'Raspberry_Pi_Logo.svg').read_text()
out = '// gerado por tools/make-logos.py a partir de port/logos (ver LEIAME.md la)\n'
out += emit('logoMSX', render(msx, 2048), 46) + emit('logoPi', render(pi, 1096), 80)
out += emit('logoOpenMSX', openmsx(48), 48)
gen = generations()
out += emit('logoGen', gen, round(gen.height * 30 / 38))
(ROOT / 'src/logos.inc').write_text(out)
