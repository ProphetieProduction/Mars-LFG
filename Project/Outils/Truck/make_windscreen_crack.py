"""The truck's broken windscreen seen from the cab (brief 3.2, 24d): a full-screen overlay, 1920 x 1080, transparent.

A storm rock came through on the passenger's side: a crushed white star where it hit, cracks running out from it
(they fork and thin), and broken rings joining them near the hit, as laminated glass breaks. White lines with a thin
dark edge so they read on a bright storm and on the dark dashboard alike.

    uv run --with numpy --with pillow Project/Outils/Truck/make_windscreen_crack.py
    -> Project/Content/Data/Ui/H_WindscreenCrack.png (the HUD draws it in the cab once the windscreen is broken)
"""
import math
import os
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

W, H, SS = 1920, 1080, 2
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "..", "Content", "Data", "Ui", "H_WindscreenCrack.png")
rng = np.random.default_rng(2400)
cx, cy = 0.60 * W * SS, 0.30 * H * SS

lines = []  # (points, width, alpha)


def crack(x, y, angle, length, width, depth):
    pts = [(x, y)]
    step = 18 * SS
    travelled = 0.0
    while travelled < length:
        angle += rng.normal(0, 0.12)
        x += math.cos(angle) * step
        y += math.sin(angle) * step
        pts.append((x, y))
        travelled += step
        if depth < 2 and rng.random() < 0.05:
            crack(x, y, angle + rng.choice([-1, 1]) * rng.uniform(0.35, 0.8), (length - travelled) * rng.uniform(0.3, 0.6), width * 0.6, depth + 1)
    lines.append((pts, width, 0.85 - 0.2 * depth))


spokes = 15
angles = sorted(rng.uniform(0, 2 * math.pi, spokes))
for a in angles:
    crack(cx, cy, a, rng.uniform(220, 620) * SS, rng.uniform(2.0, 3.0) * SS, 0)
# broken rings joining the spokes near the hit
for r in (55, 110, 180, 270):
    for i in range(spokes):
        if rng.random() < 0.75 - r / 600:
            a0, a1 = angles[i], angles[(i + 1) % spokes] + (2 * math.pi if i == spokes - 1 else 0)
            rr = r * SS * rng.uniform(0.85, 1.15)
            mid = (a0 + a1) / 2
            pts = [(cx + math.cos(a) * rr * (1 + 0.08 * math.sin(7 * a)), cy + math.sin(a) * rr) for a in np.linspace(a0, a1, 6)]
            lines.append((pts, 1.6 * SS, 0.6))

img = Image.new("RGBA", (W * SS, H * SS), (0, 0, 0, 0))
dark = ImageDraw.Draw(img)
for pts, w, a in lines:   # the dark edge under each line
    dark.line(pts, fill=(20, 16, 12, int(110 * a)), width=int(w + 3 * SS), joint="curve")
light = Image.new("RGBA", img.size, (0, 0, 0, 0))
d = ImageDraw.Draw(light)
for pts, w, a in lines:
    d.line(pts, fill=(235, 238, 240, int(255 * a)), width=int(w), joint="curve")
# the crushed star where the rock hit
for k in range(70):
    a = rng.uniform(0, 2 * math.pi)
    r = abs(rng.normal(0, 26)) * SS
    x, y = cx + math.cos(a) * r, cy + math.sin(a) * r
    s = rng.uniform(4, 14) * SS
    d.polygon([(x + rng.normal(0, s), y + rng.normal(0, s)) for _ in range(3)], fill=(240, 240, 242, int(rng.uniform(120, 230))))
img = Image.alpha_composite(img, light)
img = img.filter(ImageFilter.GaussianBlur(0.6 * SS)).resize((W, H), Image.LANCZOS)
# only on the glass, as seen from the driver's seat: fade out over the dashboard and past the right-hand pillar
a = np.asarray(img).astype(np.float32)
yy, xx = np.mgrid[0:H, 0:W]
mask = np.clip((0.72 * H - yy) / (0.05 * H), 0, 1) * np.clip((0.78 * W - xx) / (0.03 * W), 0, 1) * np.clip((xx - 0.2 * W) / (0.04 * W), 0, 1)
a[..., 3] *= mask
img = Image.fromarray(a.astype(np.uint8), "RGBA")
img.save(OUT)
print("saved", os.path.normpath(OUT))
