"""Draws Lull.ico: the same greys sinking to black with one lit dial as the Mac icon, separately at every size. Needs Pillow."""
import math, os, sys
from PIL import Image, ImageDraw

BANDS = [(312, 62, 620, 1.1, .72, .82), (376, 46, 470, 3.0, .53, .66), (442, 40, 560, 5.2, .34, .46), (506, 30, 400, .4, .17, .23), (566, 20, 520, 2.2, .04, .04)]

def draw(size):
    big = max(512, size * 4)                        # drawn large, then brought down
    margin = 24 if size > 48 else 0                 # Windows icons fill their square more than Mac ones do
    unit = big / (1024 - 200 + 2 * margin)          # the Mac picture starts 100 in
    to = lambda v: (v - 100 + margin) * unit
    grey = lambda v: (round(v * 255),) * 3
    picture = Image.new('RGB', (big, big))
    d = ImageDraw.Draw(picture)
    def fade(a, b, y0, y1, y): return grey(a + (b - a) * min(1, max(0, (y - y0) / (y1 - y0))))
    for py in range(big):
        d.line([(0, py), (big, py)], fill=fade(.872, .90, 100, 300, py / unit + 100 - margin))
    for top, rise, wave, shift, crest, foot in BANDS:
        for px in range(big):
            a = (px / unit + 100 - margin) / wave * 2 * math.pi + shift
            y = top - rise * (.62 * math.sin(a) + .26 * math.sin(a * 2.3 + 1) + .12 * math.sin(a * 5.1))
            for py in range(int(to(y)), min(big, int(to(top + 90)) + 1)):
                picture.putpixel((px, py), fade(crest, foot, top - rise, top + 90, py / unit + 100 - margin))
            d.line([(px, to(top + 90)), (px, big)], fill=grey(foot))
    small = size <= 64
    radius, width = (178 if small else 168), (62 if size <= 32 else 48 if small else 32)
    def stroke(points, colour):
        r = width * unit / 2
        for x, y in points: d.ellipse([to(x) - r, to(y) - r, to(x) + r, to(y) + r], fill=colour)
    def arc(level, colour):
        stroke([(512 + math.cos(a) * radius, 664 + math.sin(a) * radius) for a in (math.pi * (.75 + 1.5 * level * i / 900) for i in range(901))], colour)
    arc(1, grey(.24)); arc(.66, (0xF2, 0xE2, 0x50))
    if size > 32:
        a = math.pi * (.75 + 1.5 * .66)
        stroke([(512 + math.cos(a) * r, 664 + math.sin(a) * r) for r in range(46, 99)], (0xF2, 0xE2, 0x50))
    shape = Image.new('L', (big, big))
    m = margin * unit
    ImageDraw.Draw(shape).rounded_rectangle([m, m, big - 1 - m, big - 1 - m], radius=824 * .2257 * unit, fill=255)
    picture.putalpha(shape)
    return picture.resize((size, size), Image.LANCZOS)

sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256]
images = [draw(s) for s in sizes]
out = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'Lull.ico')
images[-1].save(out, sizes=[(s, s) for s in sizes], append_images=images[:-1])
if len(sys.argv) > 1:                               # a contact sheet, to look at
    sheet = Image.new('RGB', (760, 280), (243, 243, 243)); x = 10
    for i in images: sheet.paste(i, (x, 10), i); x += i.width + 10
    sheet.save(sys.argv[1])
