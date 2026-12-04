"""The dust on the truck's windscreen (brief 3.2, point 9): one tileable grey map, 512 px, read by M_TruckGlass.

Soft blotches, dried runs and a fine powder, all mid- and low-frequency on purpose: no hairline scratches
(the old glass texture's scratches shimmered in the distance while driving). White = thick dust.

    uv run --with numpy --with pillow Project/Outils/Truck/make_windscreen.py
    -> Project/Outils/Truck/T_WindscreenDust.png (then make_truck_glass.py imports it)
"""
import os
import numpy as np
from PIL import Image

N = 512
HERE = os.path.dirname(os.path.abspath(__file__))


def noise(rng, lo, hi):
    """Tileable noise keeping only the frequencies lo..hi (cycles per tile), 0..1."""
    f = np.fft.fftfreq(N) * N
    r = np.sqrt(f[:, None] ** 2 + f[None, :] ** 2)
    keep = np.exp(-((r - (lo + hi) / 2) / ((hi - lo) / 2 + 1e-6)) ** 2)
    keep[0, 0] = 0
    x = np.real(np.fft.ifft2(np.fft.fft2(rng.standard_normal((N, N))) * keep))
    return (x - x.min()) / (x.max() - x.min())


def blur_y(x, k):
    """Smear along the tile's rows (downwards): dust that ran in the damp of a frost, then dried."""
    out = np.zeros_like(x)
    for i in range(k):
        out += np.roll(x, i, axis=0) * (1 - i / k)
    return out / out.max()


def main():
    rng = np.random.default_rng(909)
    blotch = noise(rng, 1, 5) * 0.6 + noise(rng, 4, 12) * 0.4
    blotch = np.clip((blotch - 0.35) / 0.5, 0, 1) ** 1.4
    powder = noise(rng, 18, 60)
    seeds = (noise(rng, 8, 18) > 0.74).astype(float) * noise(rng, 2, 6)
    seeds = sum(np.roll(seeds, dx, axis=1) for dx in range(-3, 4)) / 7.0   # a run is 6 to 8 px wide, never a hairline
    runs = blur_y(seeds, 70)
    dust = np.clip(0.25 + 0.55 * blotch + 0.2 * powder + 0.25 * runs, 0, 1)
    path = os.path.join(HERE, "T_WindscreenDust.png")
    Image.fromarray((dust * 255).astype(np.uint8), "L").save(path)
    print("wrote", path, "mean %.2f" % dust.mean())


if __name__ == "__main__":
    main()
