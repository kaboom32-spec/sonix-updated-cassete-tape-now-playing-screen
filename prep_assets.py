#!/usr/bin/env python3
"""Pre-scales Tyler's tape art to the R1's geometry and writes the PNGs the
firmware loads from /usr/resource/sonix/gui/tape/.

Design space is the 480x720 mockup (T4-Now). The R1 panel is 480x800, so the
tape group is scaled by S about its top-left and moved so the shell sits at
(SX, SY) with height SH. The constants here are repeated in tape.c."""
import math, os, sys
import numpy as np
from PIL import Image, ImageFilter
import cairosvg, io

# prep_assets.py OUT LAYOUT -- LAYOUT is "full" (v8) or "row" (v7A, with the key
# row). Each layout's art goes in OUT/LAYOUT; the row's icons in OUT.
ROOT = sys.argv[1]
LAYOUT = sys.argv[2] if len(sys.argv) > 2 else 'row'
OUT = os.path.join(ROOT, LAYOUT)
os.makedirs(OUT, exist_ok=True)

# --- geometry (keep in step with tape.c) ---
# (keep in step with LAYOUTS in tape.c)
if LAYOUT == 'full':
    S = 790.0 / 634.0
    SX, SY, SW, SH = 3, 5, 474, 790
    LW, LH, LX0, LY0, HUB = 710, 305, 53, 40, 134
else:
    S = 700.0 / 634.0
    SX, SY, SW, SH = 30, 15, 420, 700
    LW, LH, LX0, LY0, HUB = 630, 271, 74, 46, 119
K = 0.9421                    # the label's own scale in the design
F = K * S                     # label px per design label px
GLOSS_OPA = 0.30
MARGIN = 8                    # shadow margin around the label

def save(arr, name, mode):
    Image.fromarray(arr.astype(np.uint8), mode).save(os.path.join(OUT, name), optimize=True)

# Shell and gloss at device size.
shell = Image.open('art_shell.png').convert('RGBA').resize((SW, SH), Image.LANCZOS)
gloss = Image.open('art_gloss.png').convert('RGBA').resize((SW, SH), Image.LANCZOS)
sh = np.asarray(shell).astype(np.float32) / 255
gl = np.asarray(gloss).astype(np.float32) / 255
# Shell over black (premultiplied colour) -- what the multiply tint works on.
shell_rgb = sh[..., :3] * sh[..., 3:4]
save(shell_rgb * 255 + 0.5, 'shell.png', 'RGB')
# The gloss layer's contribution with screen blend at GLOSS_OPA:
#   out = c + G * (1 - c), G = opa * gloss * alpha
G = GLOSS_OPA * gl[..., :3] * gl[..., 3:4]
save(G * 255 + 0.5, 'gloss.png', 'RGB')

# Label mask, in device orientation: device (X, Y) <- unrotated (u, v):
#   X = LX0 + j, Y = LY0 + (LW - 1 - i), with i the u pixel and j the v pixel.
mask = Image.open('art_mask.png').convert('RGBA').split()[3]
mask_un = mask.resize((LW, LH), Image.LANCZOS)              # rows v, cols u
m_un = np.asarray(mask_un)
m_dev = np.rot90(m_un, k=1)                                  # rows: LW-1-i, cols: j
assert m_dev.shape == (LW, LH), m_dev.shape
save(m_dev, 'mask.png', 'L')

# Drop shadows of the label group, as in the design:
#   drop-shadow(0 0 1.5px rgba(0,0,0,.55)) drop-shadow(0 2px 3px rgba(0,0,0,.3))
# CSS blur radius r is a Gaussian with sigma = r / 2. The second shadow is of
# the first's result (filters chain), which is close enough to two of the mask.
big = np.zeros((LW + 2 * MARGIN, LH + 2 * MARGIN), np.float32)
big[MARGIN:MARGIN + LW, MARGIN:MARGIN + LH] = m_dev / 255.0
def blur(a, sigma):
    im = Image.fromarray((a * 255).astype(np.uint8), 'L')
    return np.asarray(im.filter(ImageFilter.GaussianBlur(sigma))).astype(np.float32) / 255
s1 = 0.55 * blur(big, 1.5 * F / 2)
s2 = 0.30 * blur(np.roll(big, int(round(2 * F)), axis=0), 3 * F / 2)
shadow = 1 - (1 - s1) * (1 - s2)
save(np.clip(shadow, 0, 1) * 255 + 0.5, 'shadow.png', 'L')

# Hub: one picture; the player turns it as it draws it.
hub = Image.open('art_hub.png').convert('RGBA')
side = max(hub.size)
sq = Image.new('RGBA', (side, side), (0, 0, 0, 0))
sq.paste(hub, ((side - hub.size[0]) // 2, (side - hub.size[1]) // 2))
sq.resize((HUB, HUB), Image.LANCZOS).save(os.path.join(OUT, 'hub.png'), optimize=True)

# Icons: the design's 22 px line icons, drawn at ICON px as alpha masks.
ICON = 26
def icon(name, body, size=26):
    svg = f'<svg xmlns="http://www.w3.org/2000/svg" width="{size}" height="{size}" viewBox="0 0 22 22">{body}</svg>'
    png = cairosvg.svg2png(bytestring=svg.encode())
    a = Image.open(io.BytesIO(png)).convert('RGBA').split()[3]
    a.save(os.path.join(ROOT, f'ic-{name}.png'), optimize=True)

ST = 'stroke="#fff" stroke-width="1.8" fill="none" stroke-linecap="round" stroke-linejoin="round"'
icon('shuffle', f'<path d="M2 6 H6 L15 16 H20 M2 16 H6 L15 6 H20 M17 3 L20 6 L17 9 M17 13 L20 16 L17 19" {ST}/>')
icon('prev', size=26, body='<path d="M5 4 V18" stroke="#fff" stroke-width="1.8" stroke-linecap="round"/><path d="M18 4 L8 11 L18 18 Z" fill="#fff"/>')
icon('pause', size=28, body='<rect x="6" y="4" width="3.5" height="14" rx="1" fill="#fff"/><rect x="12.5" y="4" width="3.5" height="14" rx="1" fill="#fff"/>')
icon('play', size=28, body='<path d="M6 3.5 L18 11 L6 18.5 Z" fill="#fff" stroke="#fff" stroke-width="1" stroke-linejoin="round"/>')
icon('next', size=26, body='<path d="M17 4 V18" stroke="#fff" stroke-width="1.8" stroke-linecap="round"/><path d="M4 4 L14 11 L4 18 Z" fill="#fff"/>')
icon('repeat', f'<path d="M4 10 V8 Q4 5 7 5 H18 M15 2 L18 5 L15 8 M18 12 V14 Q18 17 15 17 H4 M7 20 L4 17 L7 14" {ST}/>')
icon('repeat1', f'<path d="M4 10 V8 Q4 5 7 5 H18 M15 2 L18 5 L15 8 M18 12 V14 Q18 17 15 17 H4 M7 20 L4 17 L7 14" {ST}/>'
     '<path d="M10 9.2 L11.6 8.2 V13.6" stroke="#fff" stroke-width="1.5" fill="none" stroke-linecap="round" stroke-linejoin="round"/>')
icon('close', f'<path d="M5 5 L17 17 M17 5 L5 17" {ST}/>', size=20)
# Printed on the label: play/pause in its square (22 design px), shuffle and
# repeat at the strip's ends (17 design px), at this layout's label scale. They
# turn with the label, so they are drawn the label's way up.
def label_icon(name, body, design_px):
    size = max(8, round(design_px * F))
    svg = f'<svg xmlns="http://www.w3.org/2000/svg" width="{size}" height="{size}" viewBox="0 0 22 22">{body}</svg>'
    a = Image.open(io.BytesIO(cairosvg.svg2png(bytestring=svg.encode()))).convert('RGBA').split()[3]
    a.save(os.path.join(OUT, f'{name}.png'), optimize=True)
REP = f'<path d="M4 10 V8 Q4 5 7 5 H18 M15 2 L18 5 L15 8 M18 12 V14 Q18 17 15 17 H4 M7 20 L4 17 L7 14" {ST}/>'
label_icon('lp-play', '<path d="M7 4 L18 11 L7 18 Z" fill="#fff" stroke="#fff" stroke-width="1" stroke-linejoin="round"/>', 22)
label_icon('lp-pause', '<rect x="6" y="4" width="3.5" height="14" rx="1" fill="#fff"/><rect x="12.5" y="4" width="3.5" height="14" rx="1" fill="#fff"/>', 22)
label_icon('ls-shuffle', f'<path d="M2 6 H6 L15 16 H20 M2 16 H6 L15 6 H20 M17 3 L20 6 L17 9 M17 13 L20 16 L17 19" {ST}/>', 17)
label_icon('ls-repeat', REP, 17)
label_icon('ls-repeat1', REP + '<path d="M10 9.2 L11.6 8.2 V13.6" stroke="#fff" stroke-width="1.5" fill="none" stroke-linecap="round" stroke-linejoin="round"/>', 17)
label_icon('ls-lyrics', f'<path d="M3 5 H19 M3 10 H19 M3 15 H11" {ST}/><circle cx="16" cy="17" r="2.2" fill="#fff"/><path d="M18.2 17 V11" {ST}/>', 17)
label_icon('ls-more', '<circle cx="5" cy="11" r="1.8" fill="#fff"/><circle cx="11" cy="11" r="1.8" fill="#fff"/><circle cx="17" cy="11" r="1.8" fill="#fff"/>', 17)
print('ok', sorted(os.listdir(OUT)))
