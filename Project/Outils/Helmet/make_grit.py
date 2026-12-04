"""What the wind throws at the visor (Docs/CIEL-METEO.md, section 4): small impacts on the glass, and a film of dust.

    uv run --with numpy --with pillow Project/Outils/Helmet/make_grit.py

Writes into Project/Content/Data/Ui/:
- H_Impact_1..4.png (96 x 96): a grain or a pebble that hit the glass: a bright pit, a few fine cracks, a soft halo.
- H_Grit.png (1920 x 1080): fine dust settled on the visor, thicker toward the edges and the bottom, clear in the middle.
The HUD draws them over the view, inside the helmet rim (AMJHUD::PaintHud), and fades them.
"""
import os
import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
UI = os.path.normpath(os.path.join(HERE, "..", "..", "Content", "Data", "Ui"))


def save(name, rgba):
    Image.fromarray((np.clip(rgba, 0, 1) * 255).astype(np.uint8), "RGBA").save(os.path.join(UI, name), optimize=True)


def impact(seed, cracks):
    rng = np.random.default_rng(seed)
    n = 96
    y, x = np.mgrid[0:n, 0:n].astype(np.float64)
    cx, cy = n / 2 + rng.uniform(-3, 3), n / 2 + rng.uniform(-3, 3)
    r = np.hypot(x - cx, y - cy)
    ang = np.arctan2(y - cy, x - cx)
    pit = np.exp(-(r / rng.uniform(2.0, 3.2)) ** 2)
    halo = 0.25 * np.exp(-(r / rng.uniform(7, 11)) ** 2)
    lines = np.zeros_like(r)
    for _ in range(cracks):
        a0 = rng.uniform(-np.pi, np.pi)
        length = rng.uniform(10, 38)
        width = rng.uniform(0.5, 0.9)
        d = np.abs(np.sin(ang - a0)) * r                     # distance to the ray
        along = np.cos(ang - a0) * r
        on = (along > 0) & (along < length)
        lines = np.maximum(lines, on * np.exp(-(d / width) ** 2) * np.clip(1 - along / length, 0, 1) ** 0.7)
    alpha = np.clip(pit + halo + 0.8 * lines, 0, 1)
    rgb = np.stack([np.full_like(r, 0.95), np.full_like(r, 0.9), np.full_like(r, 0.82)], -1)
    return np.concatenate([rgb, alpha[..., None] * 0.9], -1)


for i, cracks in enumerate((0, 3, 5, 8)):
    save("H_Impact_%d.png" % (i + 1), impact(800 + i, cracks))

# The film: fine speckle, clumped, mostly at the edges and the bottom where dust settles.
W, H = 1920, 1080
rng = np.random.default_rng(900)
y, x = np.mgrid[0:H, 0:W].astype(np.float64)
u, v = x / (W - 1) * 2 - 1, y / (H - 1) * 2 - 1
edge = np.clip((np.abs(u) ** 3 + np.abs(v) ** 3) ** (1 / 3) - 0.35, 0, 1) / 0.75
edge = np.clip(edge + 0.35 * np.clip(v, 0, 1) ** 2, 0, 1)
small = rng.random((H // 4, W // 4))
clumps = np.array(Image.fromarray((small * 255).astype(np.uint8)).resize((W, H), Image.BILINEAR)) / 255.0
specks = (rng.random((H, W)) < 0.06) * rng.uniform(0.4, 1.0, (H, W))
alpha = np.clip(edge ** 1.4 * (0.35 + 0.65 * clumps) * 0.8 + specks * (0.15 + 0.6 * edge), 0, 1)
rgb = np.stack([np.full((H, W), 0.62), np.full((H, W), 0.42), np.full((H, W), 0.27)], -1)
save("H_Grit.png", np.concatenate([rgb, alpha[..., None]], -1))
print("ok")
