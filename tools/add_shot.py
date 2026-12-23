"""Adds a screenshot to the picture file of a saved game: add_shot.py <shot.bmp> <N.ngb, or a new .png>. Needs pillow."""
import sys, io, os
from PIL import Image
bmp, out = sys.argv[1:3]; b = io.BytesIO(); Image.open(bmp).convert('RGB').crop((0, 0, 640, 400)).save(b, 'PNG', optimize=True); old = b''
if out.endswith('.ngb'):
    old = open(out, 'rb').read(); assert len(old) >= 12304 and old[12:16] == bytes.fromhex('abcdf001'), 'not a picture file'; old = old[:12304]
open(out + '.new', 'wb').write(old + b.getvalue()); os.replace(out + '.new', out); print(out, len(old), '+', len(b.getvalue()))
