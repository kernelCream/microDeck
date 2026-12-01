#!/usr/bin/env python3
"""Tile simulator screenshots into a contact sheet: sheet.py out.png file1.png file2.png ..."""
import sys
from PIL import Image
out, files = sys.argv[1], sys.argv[2:]
ims = [Image.open(f) for f in files]
w, h = ims[0].size
cols = 2
rows = (len(ims) + cols - 1) // cols
sheet = Image.new('RGB', (w * cols + 10 * (cols - 1), (h + 10) * rows), (60, 60, 60))
for i, im in enumerate(ims):
    sheet.paste(im, ((i % cols) * (w + 10), (i // cols) * (h + 10)))
sheet.save(out)
