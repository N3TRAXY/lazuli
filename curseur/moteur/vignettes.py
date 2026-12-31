#!/usr/bin/env python3
"""Refait lazuli/ui/perso/races/<id>.png avec le moteur (à relancer après un changement dans races.js ou dans le dessin du chat).
usage : vignettes.py [commande qui lance un .exe, ex. wine]      demande Pillow"""
import os, re, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from PIL import Image
ici = os.path.dirname(os.path.abspath(__file__)); laz = os.path.join(ici, '..', 'lazuli'); out = os.path.join(laz, 'ui', 'perso', 'races')
os.makedirs(out, exist_ok=True)
races = [re.findall(r"'[^']*'|\d+", l) for l in re.findall(r"^  \[('.*)\],", open(os.path.join(laz, 'ui', 'perso', 'races.js'), encoding='utf-8').read(), re.M)]
tmp = tempfile.mkdtemp()
def une(r):
    v = [x.strip("'") for x in r]; f = os.path.join(tmp, v[0] + '.png')
    w = 'Z:' + f.replace('/', '\\') if sys.argv[1:] else f
    subprocess.run([*sys.argv[1:], os.path.join(laz, 'tools', 'curseur', 'LazuliCurseur.exe'), '--preview', w, ' '.join(v[2:13] + [v[14] if len(v) > 14 else '0', v[15] if len(v) > 15 else '0', '0', v[16] if len(v) > 16 else 'e5484d', 'e9b53a', v[13] if len(v) > 13 else '0', '0']), '1'], check=True)
    im = Image.open(f).convert('RGBA'); x0, y0, x1, y1 = im.getbbox(); c = (x0 + x1) // 2; t = 212; b = min(320, y1 + 4)
    im.crop((c - t // 2, b - t, c + t // 2, b)).resize((144, 144), Image.LANCZOS).quantize(96, method=Image.Quantize.FASTOCTREE).save(os.path.join(out, v[0] + '.png'), optimize=True)
with ThreadPoolExecutor(4) as ex: list(ex.map(une, races))
print(len(races), 'vignettes')
