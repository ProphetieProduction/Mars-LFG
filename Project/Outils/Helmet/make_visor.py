"""The helmet visor seen from inside: the rim around the view, a faint gasket, a soft reflection.

    uv run --with numpy --with pillow Project/Outils/Helmet/make_visor.py

Writes Project/Content/Data/Ui/H_Visor.png (1920 x 1080, transparent in the middle). The HUD draws it
over the whole screen, under its own panels, whenever the player is in first person (AMJHUD::PaintHud).
"""
import os
import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.normpath(os.path.join(HERE, "..", "..", "Content", "Data", "Ui", "H_Visor.png"))
W, H = 1920, 1080


def smooth(a, lo, hi):
    t = np.clip((a - lo) / (hi - lo), 0, 1)
    return t * t * (3 - 2 * t)


y, x = np.mgrid[0:H, 0:W].astype(np.float64)
u = (x / (W - 1)) * 2 - 1                     # -1 left .. 1 right
v = (y / (H - 1)) * 2 - 1                     # -1 top .. 1 bottom
# The opening: a rounded shape a little larger than the screen, lower at the chin.
a = 1.10
b = np.where(v > 0, 1.03, 1.16)
p = 3.4
d = (np.abs(u / a) ** p + np.abs(v / b) ** p) ** (1.0 / p)

rim = smooth(d, 0.84, 1.08) * 0.94            # dark padding, soft towards the middle
gasket = np.exp(-((d - 0.90) / 0.012) ** 2) * 0.10
arc = np.exp(-((v - (-0.80 + 0.13 * u * u)) / 0.022) ** 2) * smooth(-np.abs(u), -0.75, -0.15) * 0.07  # reflection, top

alpha = np.clip(rim + gasket + arc, 0, 1)
shade = np.clip(0.025 + 0.85 * gasket / np.maximum(alpha, 1e-4) + 0.95 * arc / np.maximum(alpha, 1e-4), 0, 1)
rgb = np.stack([shade * 1.0, shade * 0.98, shade * 1.02], -1)
img = np.concatenate([rgb, alpha[..., None]], -1)
Image.fromarray((np.clip(img, 0, 1) * 255).astype(np.uint8), "RGBA").save(OUT, optimize=True)
print("written", OUT, os.path.getsize(OUT) // 1024, "KB")
