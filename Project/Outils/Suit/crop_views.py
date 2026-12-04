"""Cut the three views of the suit out of the Comp suit page (Docs/Comp/02-suit.jpg), for Tripo multi-view.

    uv run --with pillow Project/Outils/Suit/crop_views.py
"""
import os
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.normpath(os.path.join(HERE, "..", "..", "..", "Docs", "Comp", "02-suit.jpg"))
img = Image.open(SRC).convert("RGB")
views = {"front": (440, 88, 665, 600), "side": (862, 120, 1022, 498), "back": (1090, 120, 1250, 498)}
for name, box in views.items():
    v = img.crop(box)
    w, h = v.size
    s = 1024 / max(w, h)
    v = v.resize((int(w * s), int(h * s)), Image.LANCZOS)
    canvas = Image.new("RGB", (1024, 1024), (16, 16, 18))
    canvas.paste(v, ((1024 - v.width) // 2, (1024 - v.height) // 2))
    canvas.save(os.path.join(HERE, f"suit_{name}.png"))
    print(name, box)

# Clean the callouts: the green lines and dots of the page's labels, and stray label letters.
import numpy as np
from PIL import ImageFilter
for name in ("front", "back"):
    path = os.path.join(HERE, f"suit_{name}.png")
    a = np.asarray(Image.open(path)).astype(np.int32)
    r, g, b = a[..., 0], a[..., 1], a[..., 2]
    green = (g > r + 35) & (g > b + 10)
    mask = Image.fromarray((green * 255).astype(np.uint8)).filter(ImageFilter.MaxFilter(9))
    m = np.asarray(mask) > 0
    out = a.copy()
    fill = np.asarray(Image.fromarray(a.astype(np.uint8)).filter(ImageFilter.MedianFilter(25))).astype(np.int32)
    out[m] = fill[m]
    out[np.asarray(mask) > 0] = np.where(fill[m] > 0, fill[m], out[m])
    if name == "front":
        out[640:740, 230:305] = (16, 16, 18)       # a label letter left of the arm
    Image.fromarray(out.astype(np.uint8)).save(path)
    print("cleaned", name, int(m.sum()), "pixels")

# Faint greenish leftovers: back to the suit's neutral grey (keeps the shoulder patch on the front).
for name in ("front", "back"):
    path = os.path.join(HERE, f"suit_{name}.png")
    a = np.asarray(Image.open(path)).astype(np.int32)
    r, g, b = a[..., 0], a[..., 1], a[..., 2]
    tint = (g > r + 12)
    if name == "front":
        tint[215:270, 645:700] = False
    grey = ((r + g + b) // 3)[..., None].repeat(3, -1)
    a[tint] = grey[tint]
    Image.fromarray(a.astype(np.uint8)).save(path)
    print("neutralised", name, int(tint.sum()))
