"""Heights of the AP-1 site, for the Unreal Landscape. The one source of the ground's shape.

    uv run --with numpy --with pillow Project/Outils/Terrain/make_heightmap.py

Writes, next to this script:
  Heightmap.r16   1009 x 1009 16-bit values, the format Unreal's Landscape imports (first row = min Y)
  Preview.png     hillshade seen from above, north up, to check the shape by eye
Then make_landscape.py (inside Unreal) builds the Landscape from Heightmap.r16.

World axes as in Site.json: x = north, y = east, metres. Unreal: X = x * 100, Y = y * 100 (cm).
The landscape covers 2 km x 2 km centred on the site. Quads are 2000 / 1008 m.
Stored value = 32768 + height_cm * 128 / SCALE_Z, so with SCALE_Z = 100 the range is -256 m .. +256 m.

Shape:
  - on the site (about 470 m around the centre): long swells of a few metres, rolling ground, small bumps
    under the feet, small craters. Slopes stay drivable for the truck.
  - every place of Site.json (ships, hub modules, drills, refineries...) sits on a locally flat pad, so the
    gold places and the machines stand level; the hub as a whole is calmer.
  - beyond the site, the ground rises into mountains, higher towards the edges, so the horizon is not flat.
"""
import json, math, os
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
SITE = os.path.join(ROOT, "Content", "Data", "Site.json")

N = 1009                      # vertices per side: 16 components x 63 quads + 1
HALF = 1000.0                 # metres from the centre to an edge
SCALE_Z = 100.0               # landscape Z scale, see above
SWELL = 11.0                  # long swells across the site: about +-3 m, more in places


# ---------------------------------------------------------------- noise (value noise, written for this game)
def _hash(ix, iy, seed):
    h = (ix * 374761393 + iy * 668265263 + seed * 1442695041) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((h ^ (h >> 16)) & 0xFFFF) / 65535.0


def vnoise(x, y, seed):
    ix = np.floor(x).astype(np.int64); iy = np.floor(y).astype(np.int64)
    fx = x - ix; fy = y - iy
    ux = fx * fx * (3 - 2 * fx); uy = fy * fy * (3 - 2 * fy)
    a = _hash(ix, iy, seed); b = _hash(ix + 1, iy, seed)
    c = _hash(ix, iy + 1, seed); d = _hash(ix + 1, iy + 1, seed)
    return (a + (b - a) * ux) + ((c + (d - c) * ux) - (a + (b - a) * ux)) * uy


def _turn(x, y, o):
    """Each octave is turned by a different angle, so no grid lines up from one octave to the next."""
    a = 0.61 + 1.13 * o
    c, s = math.cos(a), math.sin(a)
    return x * c - y * s, x * s + y * c


def fbm(x, y, seed, octaves=4, gain=0.5):
    """About -0.5 .. 0.5."""
    total = np.zeros_like(x); amp = 1.0; norm = 0.0; f = 1.0
    for o in range(octaves):
        u, v = _turn(x * f, y * f, o)
        total += amp * (vnoise(u + 17.3 * o, v - 9.1 * o, seed + o) - 0.5)
        norm += amp; amp *= gain; f *= 2.03
    return total / norm


def ridged(x, y, seed, octaves=4):
    """0 .. 1, sharp crests. The coordinates are warped first, so crests wind like real ridges."""
    wx = x + 0.55 * fbm(x * 0.7 + 1.3, y * 0.7 - 2.1, seed + 51, 3)
    wy = y + 0.55 * fbm(x * 0.7 - 4.2, y * 0.7 + 0.9, seed + 52, 3)
    total = np.zeros_like(x); amp = 1.0; norm = 0.0; f = 1.0
    for o in range(octaves):
        u, v = _turn(wx * f, wy * f, o)
        n = 1.0 - np.abs(2.0 * vnoise(u + 5.7 * o, v + 3.3 * o, seed + 10 * o) - 1.0)
        total += amp * n * n
        norm += amp; amp *= 0.45; f *= 2.1
    return total / norm


def smooth(a, lo, hi):
    t = np.clip((a - lo) / (hi - lo), 0.0, 1.0)
    return t * t * (3 - 2 * t)


def crater(X, Y, cx, cy, R, depth, rim):
    d = np.sqrt((X - cx) ** 2 + (Y - cy) ** 2) / R
    return -depth * np.clip(1 - d * d, 0, 1) ** 1.5 + rim * np.exp(-((d - 1.0) / 0.3) ** 2)


# ---------------------------------------------------------------- the site
def pads():
    """(x, y, radius in m) for every place of Site.json that stands on the ground."""
    radius = {"SM_ShipFallen": 34, "SM_Capsule": 9, "SM_Truck": 9, "SM_FuelTrailer": 7, "SM_DrillBase": 16,
              "SM_Refinery": 24, "SM_HubPile": 12, "SM_Greenhouse": 22, "SM_SolarArray": 18, "SM_Quarters": 17,
              "SM_ChargeStation": 8, "SM_ReturnShip": 30, "SM_CargoShip": 36, "SM_TunnelCrates": 12,
              "SM_TunnelMachine": 26, "SM_GarfTruck_Body": 9, "SM_Cabin_Body": 7, "SM_PowerCell": 1.5,
              "SM_DebrisRamp": 3.2, "SM_PortablePanel": 3}
    site = json.load(open(SITE, encoding="utf-8"))
    out = []
    for t in site["things"]:
        if "x" in t and t.get("mesh") in radius and not (t["x"] == 0 and t["y"] == 0):
            r = radius[t["mesh"]] * t.get("scale", 1.0)
            out.append((float(t["x"]), float(t["y"]), max(r, 6.0)))
    for rb in site.get("robots", []):
        out.append((float(rb["x"]), float(rb["y"]), 5.0))
    # The hub plaza (cityPlan PZ, brief 3.3 section 42): open, level ground in the middle of the city.
    for pc in site.get("cityPlan", {}).get("parcels", []):
        if pc.get("type") == "plaza" and pc.get("tier") == 1:
            out.append((float(pc["x"]), float(pc["y"]), 30.0))
    return out


def roads(X, Y):
    """0..1: how much a point lies on a tier-1 road, convoy corridor or robot lane of cityPlan.lines (section 42:
    packed ground, the small relief smoothed out, a few centimetres lower)."""
    site = json.load(open(SITE, encoding="utf-8"))
    half = {"road": 4.0, "convoy": 6.0, "robot": 2.0}
    w = np.zeros_like(X)
    for line in site.get("cityPlan", {}).get("lines", []):
        if line.get("tier") != 1 or line.get("kind") not in half:
            continue
        hw = half[line["kind"]]
        pts = line["points"]
        for (ax, ay), (bx, by) in zip(pts[:-1], pts[1:]):
            dx, dy = bx - ax, by - ay
            L2 = dx * dx + dy * dy or 1e-6
            t = np.clip(((X - ax) * dx + (Y - ay) * dy) / L2, 0.0, 1.0)
            d = np.hypot(X - (ax + t * dx), Y - (ay + t * dy))
            w = np.maximum(w, 1.0 - smooth(d, hw, hw * 2.0))
    return w


def reach(pr):
    """Where a pad of flat radius pr has blended back into the ground."""
    return pr * 1.7 + 8.0


def pad_groups():
    """Pads whose blends overlap, gathered into groups."""
    ps = pads()
    parent = list(range(len(ps)))

    def root(i):
        while parent[i] != i:
            i = parent[i]
        return i
    for i in range(len(ps)):
        for j in range(i + 1, len(ps)):
            if math.hypot(ps[i][0] - ps[j][0], ps[i][1] - ps[j][1]) < reach(ps[i][2]) + reach(ps[j][2]):
                parent[root(i)] = root(j)
    groups = {}
    for i, p in enumerate(ps):
        groups.setdefault(root(i), []).append(p)
    return list(groups.values())


def heights(X, Y):
    r = np.sqrt(X * X + Y * Y)
    th = np.arctan2(Y, X)

    # --- site ground
    swell = SWELL * fbm(X / 190.0, Y / 190.0, 101, 3, 0.45)           # long swells, a few metres
    roll = 2.2 * fbm(X / 45.0 + 3.1, Y / 45.0 - 7.7, 202, 3)          # rolling ground
    bumps = 0.34 * fbm(X / 8.5, Y / 8.5, 303, 2, 0.55)                # under the feet
    dunes = 0.45 * np.sin(X * 0.045 + 3.0 * fbm(X / 150.0, Y / 150.0, 404, 2)) * np.sin(Y * 0.021 + 1.3) \
        * smooth(fbm(X / 260.0, Y / 260.0, 505, 2), -0.05, 0.15)
    pits = np.zeros_like(X)
    rng = np.random.default_rng(7)
    for _ in range(70):
        a = rng.uniform(0, 2 * np.pi); rr = 470 * math.sqrt(rng.uniform(0.004, 1.0)); R = rng.uniform(4.0, 15.0)
        pits += crater(X, Y, rr * math.cos(a), rr * math.sin(a), R, 0.07 * R, 0.02 * R)

    # Calmer at the hub plaza (city centre, cityPlan), where the base is laid out.
    calm = 1.0 - 0.7 * (1.0 - smooth(np.sqrt((X + 60.0) ** 2 + (Y - 20.0) ** 2), 60.0, 110.0))
    road = roads(X, Y)
    detail = (roll + bumps + dunes + pits) * calm * (1.0 - 0.75 * road)
    ground = swell + detail - 0.04 * road

    # --- flat pads under the places. Pads that touch form one group and share one height (the mean of the
    # swell at their centres), so a group of places — the hub, the cargo ship and its machine — stands level.
    for group in pad_groups():
        level = np.mean([SWELL * fbm(np.array([px / 190.0]), np.array([py / 190.0]), 101, 3, 0.45)[0] for (px, py, pr) in group])
        w = np.zeros_like(X)
        for (px, py, pr) in group:
            d = np.sqrt((X - px) ** 2 + (Y - py) ** 2)
            w = np.maximum(w, 1.0 - smooth(d, pr, reach(pr)))
        ground = ground * (1 - w) + level * w

    # --- mountains beyond the site
    start = 495 + 14 * np.sin(3 * th + 1.0) + 9 * np.sin(5 * th + 2.3)
    m = smooth(r, start, start + 330)
    variety = 0.5 + 0.6 * smooth(fbm(np.cos(th) * 1.6 + 4.0, np.sin(th) * 1.6 + 4.0, 606, 2), -0.2, 0.25)
    range_ = ridged(X / 380.0 + 2.2, Y / 380.0 - 1.4, 707, 5) ** 1.35 * 175.0 * variety
    foot = (fbm(X / 150.0, Y / 150.0, 808, 4) + 0.5) * 22.0 + (fbm(X / 24.0, Y / 24.0, 909, 3) + 0.5) * 2.0
    edge = smooth(np.maximum(np.abs(X), np.abs(Y)), 700.0, 990.0) * 55.0
    mountains = range_ + foot + edge
    return ground + mountains * m


def main():
    axis = np.linspace(-HALF, HALF, N)
    X, Y = np.meshgrid(axis, axis)          # rows = y (east), columns = x (north): row 0 is min Y, as Unreal reads it
    # Careful: Unreal's landscape X is our x (north), its Y is our y (east). meshgrid(axis, axis) gives
    # X varying along columns and Y along rows, which is that layout.
    H = heights(X, Y)
    H -= H[N // 2, N // 2]                  # the centre of the site at Z = 0

    step = 2 * HALF / (N - 1)
    gy, gx = np.gradient(H, step)
    slope = np.degrees(np.arctan(np.hypot(gx, gy)))
    r = np.hypot(X, Y)
    site = r < 460
    print("HEIGHTMAP %d x %d, quad %.3f m" % (N, N, step))
    print("  site: z %.2f .. %.2f m, slope mean %.1f, 99%% %.1f, max %.1f deg"
          % (H[site].min(), H[site].max(), slope[site].mean(), np.percentile(slope[site], 99), slope[site].max()))
    print("  all:  z %.1f .. %.1f m" % (H.min(), H.max()))
    for (px, py, pr) in pads():
        i = int(round((py + HALF) / step)); j = int(round((px + HALF) / step))
        k = max(1, int(pr * 0.6 / step))
        patch = slope[i - k:i + k + 1, j - k:j + k + 1]
        if patch.max() > 2.5:
            print("  pad at %.0f, %.0f: max slope %.1f deg" % (px, py, patch.max()))

    stored = np.clip(np.round(32768 + H * 100.0 * 128.0 / SCALE_Z), 0, 65535).astype("<u2")
    stored.tofile(os.path.join(HERE, "Heightmap.r16"))

    # Hillshade preview, north up (x up), east right (y right).
    from PIL import Image
    light = np.array([-0.5, -0.6, 0.62]); light /= np.linalg.norm(light)
    nx, ny = -gx, -gy                        # gx = d/dx (north), gy = d/dy (east)
    shade = (nx * light[0] + ny * light[1] + light[2]) / np.sqrt(nx * nx + ny * ny + 1)
    tint = np.clip((H - H.min()) / (H.max() - H.min() + 1e-6), 0, 1)
    img = np.stack([0.55 + 0.35 * tint, 0.33 + 0.25 * tint, 0.22 + 0.2 * tint], -1) * np.clip(shade, 0.15, 1)[..., None]
    img = np.flipud(np.transpose(img, (1, 0, 2)))   # rows = x from north (top) to south
    Image.fromarray((np.clip(img, 0, 1) * 255).astype(np.uint8)).resize((1008, 1008)).save(os.path.join(HERE, "Preview.png"))
    print("written:", os.path.join(HERE, "Heightmap.r16"))


if __name__ == "__main__":
    main()
