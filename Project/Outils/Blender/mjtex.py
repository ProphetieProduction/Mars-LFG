"""MegaJam2026 - procedural PBR texture generator (numpy only, deterministic).

Writes <Name>_BC.png (sRGB base colour), <Name>_N.png (OpenGL normal),
<Name>_ORM.png (R=occlusion, G=roughness, B=metallic) into ./textures.
All textures tile seamlessly (spectral noise + wrapped stamping).
"""
import os, zlib, struct
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
TEX_DIR = os.path.join(HERE, "textures")


# ----------------------------------------------------------------- io
def write_png(path, arr):
    a = (np.clip(arr, 0.0, 1.0) * 255.0 + 0.5).astype(np.uint8)
    if a.ndim == 2:
        a = a[:, :, None]
    h, w, c = a.shape
    raw = np.concatenate([np.zeros((h, 1), np.uint8), a.reshape(h, w * c)], axis=1).tobytes()

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    ct = {1: 0, 3: 2, 4: 6}[c]
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, ct, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


# ----------------------------------------------------------------- noise helpers
def norm01(a):
    return (a - a.min()) / max(1e-9, (a.max() - a.min()))


def fbm(n, beta=2.0, seed=0, lo=1.0, hi=None):
    rng = np.random.default_rng(seed)
    f = np.fft.fftfreq(n) * n
    fx, fy = np.meshgrid(f, f)
    k = np.sqrt(fx * fx + fy * fy)
    k[0, 0] = 1.0
    amp = k ** (-beta / 2.0)
    amp[k < lo] = 0.0
    if hi:
        amp[k > hi] = 0.0
    amp[0, 0] = 0.0
    spec = amp * np.exp(2j * np.pi * rng.random((n, n)))
    return norm01(np.real(np.fft.ifft2(spec)))


def blur(a, sx, sy=None):
    sy = sx if sy is None else sy
    n = a.shape[0]
    f = np.fft.fftfreq(n)
    fx, fy = np.meshgrid(f, f)
    g = np.exp(-2.0 * np.pi ** 2 * ((sx * fx) ** 2 + (sy * fy) ** 2))
    return np.real(np.fft.ifft2(np.fft.fft2(a) * g))


def sstep(a, lo, hi):
    t = np.clip((a - lo) / (hi - lo), 0.0, 1.0)
    return t * t * (3 - 2 * t)


def normal_map(h, strength):
    dx = (np.roll(h, -1, 1) - np.roll(h, 1, 1)) * 0.5 * strength
    dy = (np.roll(h, -1, 0) - np.roll(h, 1, 0)) * 0.5 * strength
    nz = 1.0 / np.sqrt(dx * dx + dy * dy + 1.0)
    return np.stack([-dx * nz * 0.5 + 0.5, dy * nz * 0.5 + 0.5, nz * 0.5 + 0.5], -1)


def mix(a, b, t):
    if np.ndim(t) == 2 and (np.ndim(a) == 3 or np.ndim(b) == 3 or np.ndim(a) == 1 or np.ndim(b) == 1):
        t = t[:, :, None]
    return a * (1 - t) + b * t


def col(c, n):
    return np.broadcast_to(np.array(c, float), (n, n, 3)).copy()


def stamp_discs(n, count, rmin, rmax, seed, dome=True):
    rng = np.random.default_rng(seed)
    m = np.zeros((n, n))
    for _ in range(count):
        r = rng.uniform(rmin, rmax)
        cx, cy = rng.random(2) * n
        ri = int(r) + 2
        o = np.arange(-ri, ri + 1)
        yy, xx = np.meshgrid(o, o, indexing="ij")
        ax = rng.uniform(0.7, 1.3)
        d = np.sqrt((xx * ax) ** 2 + (yy / ax) ** 2) / r
        v = np.sqrt(np.clip(1 - d * d, 0, 1)) if dome else (d < 1).astype(float)
        ix = np.ix_((o + int(cy)) % n, (o + int(cx)) % n)
        m[ix] = np.maximum(m[ix], v * rng.uniform(0.5, 1.0))
    return m


def scratches(n, count, seed, maxlen=140):
    rng = np.random.default_rng(seed)
    m = np.zeros((n, n))
    for _ in range(count):
        x, y = rng.random(2) * n
        ang = rng.uniform(0, 2 * np.pi)
        L = int(rng.integers(8, maxlen))
        t = np.arange(L)
        curve = rng.uniform(-0.002, 0.002)
        a = ang + curve * t
        xs = (x + np.cumsum(np.cos(a))).astype(int) % n
        ys = (y + np.cumsum(np.sin(a))).astype(int) % n
        m[ys, xs] = np.maximum(m[ys, xs], rng.uniform(0.3, 1.0))
    return m


def panels(n, seed, min_px=150, stop=0.25, line=2, rivet_sp=40, rivets=True):
    """Recursive panel subdivision. Returns groove mask, per-panel tint, rivet mask."""
    rng = np.random.default_rng(seed)
    rects = [(0, 0, n, n)]
    out = []
    while rects:
        x0, y0, x1, y1 = rects.pop()
        w, h = x1 - x0, y1 - y0
        if max(w, h) < min_px * 2 or (max(w, h) < min_px * 4 and rng.random() < stop):
            out.append((x0, y0, x1, y1))
            continue
        f = rng.uniform(0.35, 0.65)
        if w >= h:
            xm = x0 + int(w * f)
            rects += [(x0, y0, xm, y1), (xm, y0, x1, y1)]
        else:
            ym = y0 + int(h * f)
            rects += [(x0, y0, x1, ym), (x0, ym, x1, y1)]
    groove = np.zeros((n, n))
    tint = np.zeros((n, n))
    riv = np.zeros((n, n))
    o = np.arange(-3, 4)
    yy, xx = np.meshgrid(o, o, indexing="ij")
    dot = np.clip(1 - (xx * xx + yy * yy) / 9.0, 0, 1)
    for (x0, y0, x1, y1) in out:
        tint[y0:y1, x0:x1] = rng.random()
        for k in range(-line, line + 1):
            groove[(y0 + k) % n, x0:x1] = 1
            groove[y0:y1, (x0 + k) % n] = 1
        if rivets:
            ins = 12
            pts = []
            for x in range(x0 + ins, x1 - ins + 1, rivet_sp):
                pts += [(x, y0 + ins), (x, y1 - ins)]
            for y in range(y0 + ins, y1 - ins + 1, rivet_sp):
                pts += [(x0 + ins, y), (x1 - ins, y)]
            for (x, y) in pts:
                ix = np.ix_((o + y) % n, (o + x) % n)
                riv[ix] = np.maximum(riv[ix], dot)
    return groove, tint, riv


DUST = (0.62, 0.36, 0.22)


def save_set(name, bc, h, n_strength, ao, rough, metal, extra_n=None):
    os.makedirs(TEX_DIR, exist_ok=True)
    n = bc.shape[0]
    nm = normal_map(h, n_strength)
    orm = np.stack([np.broadcast_to(ao, (n, n)), np.broadcast_to(rough, (n, n)), np.broadcast_to(metal, (n, n))], -1)
    write_png(os.path.join(TEX_DIR, name + "_BC.png"), bc)
    write_png(os.path.join(TEX_DIR, name + "_N.png"), nm)
    write_png(os.path.join(TEX_DIR, name + "_ORM.png"), orm)


# ----------------------------------------------------------------- generators
def gen_paint(name, color, seed, n=1024, min_px=150, dust=0.5, scr=260, rough=0.5):
    groove, tint, riv = panels(n, seed, min_px=min_px)
    g = np.clip(blur(groove, 1.2) * 1.6, 0, 1)
    r = blur(riv, 0.8)
    peel = fbm(n, 1.2, seed + 1, lo=20)
    low = fbm(n, 2.6, seed + 2)
    sc = scratches(n, scr, seed + 3)
    sc = np.clip(blur(sc, 0.6) * 2.2, 0, 1) * sstep(fbm(n, 2.2, seed + 4), 0.35, 0.7)
    chips = sstep(fbm(n, 2.0, seed + 5, lo=6), 0.80, 0.84) * 0.9
    wear = np.clip(sc + chips, 0, 1)
    d = np.clip(sstep(low, 0.45, 0.85) * dust + blur(groove, 6) * 2.0 * dust, 0, 1)
    streak = norm01(blur(fbm(n, 1.5, seed + 6, lo=8), 1.0, 60.0))
    h = -g * 3.0 + r * 2.0 + peel * 0.25 - wear * 0.6
    bc = col(color, n) * (0.94 + 0.10 * tint[:, :, None]) * (0.9 + 0.1 * streak[:, :, None])
    bc = mix(bc, np.array([0.50, 0.51, 0.52]), wear)
    bc = mix(bc, bc * 0.35, g * 0.8)
    bc = mix(bc, np.array(DUST) * (0.8 + 0.4 * low[:, :, None]), d * 0.75)
    ao = 1 - g * 0.55 - r * 0.15
    ro = np.clip(rough + (peel - 0.5) * 0.15 + d * 0.3 - wear * 0.15, 0.05, 1)
    me = np.clip(wear * 0.9 * (1 - d), 0, 1)
    save_set(name, bc, h, 2.2, ao, ro, me)


def gen_metal(name, color, seed, n=1024, rough=0.42, min_px=260, dust=0.35, wear_col=(0.42, 0.42, 0.43)):
    rng = np.random.default_rng(seed)
    brush = norm01(blur(rng.random((n, n)), 40.0, 0.7))
    groove, tint, riv = panels(n, seed, min_px=min_px, rivet_sp=64)
    g = np.clip(blur(groove, 1.0) * 1.5, 0, 1)
    r = blur(riv, 0.8)
    low = fbm(n, 2.4, seed + 2)
    wear = sstep(fbm(n, 1.8, seed + 3, lo=4), 0.62, 0.75) * 0.7 + np.clip(blur(scratches(n, 200, seed + 4), 0.6) * 2, 0, 1) * 0.6
    wear = np.clip(wear, 0, 1)
    d = np.clip(sstep(low, 0.5, 0.9) * dust + blur(groove, 5) * 1.5 * dust, 0, 1)
    bc = col(color, n) * (0.85 + 0.3 * brush[:, :, None]) * (0.95 + 0.1 * tint[:, :, None])
    bc = mix(bc, np.array(wear_col), wear * 0.6)
    bc = mix(bc, bc * 0.4, g * 0.8)
    bc = mix(bc, np.array(DUST), d * 0.7)
    h = -g * 2.5 + r * 2.5 + brush * 0.3
    ao = 1 - g * 0.5 - r * 0.1
    ro = np.clip(rough + (brush - 0.5) * 0.2 + d * 0.4 - wear * 0.1, 0.05, 1)
    me = np.clip(1.0 - d * 0.9, 0, 1)
    save_set(name, bc, h, 2.0, ao, ro, me)


def gen_regolith(name="T_Regolith", n=2048, seed=11):
    base = fbm(n, 2.8, seed)
    fine = fbm(n, 1.4, seed + 1, lo=24)
    y, x = np.mgrid[0:n, 0:n] / n
    warp = fbm(n, 3.0, seed + 2)
    ripple = np.sin(2 * np.pi * (x * 3 + y * 22) + warp * 9.0) * 0.5 + 0.5
    ripple = ripple * sstep(fbm(n, 3.0, seed + 3), 0.3, 0.7)
    peb = np.clip(stamp_discs(n, 330, 4, 22, seed + 4) * (0.35 + 1.1 * fbm(n, 1.6, seed + 9, lo=10)), 0, 1)
    peb2 = stamp_discs(n, 2600, 1.5, 5, seed + 5)
    pm = sstep(peb, 0.02, 0.2)
    h = base * 30 + ripple * 5 + fine * 3.5 + peb * 14 + peb2 * 3
    c0 = np.array([0.46, 0.24, 0.13]); c1 = np.array([0.70, 0.42, 0.25]); c2 = np.array([0.60, 0.33, 0.19])
    t = norm01(base * 0.6 + fine * 0.25 + ripple * 0.15)
    bc = mix(mix(col(c0, n), c2, sstep(t, 0.1, 0.55)), c1, sstep(t, 0.5, 0.95))
    rk = np.array([0.45, 0.29, 0.20]) * (0.75 + 0.6 * fbm(n, 1.6, seed + 6, lo=6)[:, :, None])
    bc = mix(bc, rk, pm * 0.7)
    bc = mix(bc, np.array([0.30, 0.17, 0.11]), sstep(peb2, 0.1, 0.5) * 0.5)
    hb = blur(h, 10)
    cav = np.clip((hb - h) / 10.0, 0, 1)
    bc = bc * (1 - 0.45 * cav[:, :, None])
    ao = 1 - cav * 0.6
    ro = np.clip(0.92 - pm * 0.15 + fine * 0.05, 0, 1)
    save_set(name, bc, h, 1.3, ao, ro, 0.0)


def gen_rock(name="T_Rock", n=1024, seed=21):
    a = fbm(n, 2.4, seed)
    ridg = 1 - np.abs(2 * fbm(n, 2.2, seed + 1) - 1)
    fine = fbm(n, 1.3, seed + 2, lo=16)
    y, x = np.mgrid[0:n, 0:n] / n
    strata = np.sin(2 * np.pi * (y * 14) + a * 14 + x * 2 * np.pi)
    strata = sstep(strata, -0.2, 0.9)
    cr = np.abs(fbm(n, 2.0, seed + 3, lo=3) - 0.5)
    crack = 1 - sstep(cr, 0.0, 0.012)
    crack = np.clip(blur(crack, 0.8) * 1.4, 0, 1)
    h = a * 30 + ridg * 16 + strata * 9 + fine * 5 - crack * 12
    c0 = np.array([0.33, 0.21, 0.15]); c1 = np.array([0.52, 0.36, 0.26]); c2 = np.array([0.42, 0.30, 0.25])
    bc = mix(mix(col(c0, n), c1, sstep(a * 0.6 + fine * 0.4, 0.2, 0.8)), c2, strata * 0.55)
    bc = mix(bc, bc * 0.3, crack)
    cav = np.clip((blur(h, 8) - h) / 8.0, 0, 1)
    bc = mix(bc, np.array(DUST) * 1.05, sstep(cav, 0.15, 0.6) * 0.6)
    ao = 1 - np.clip(cav * 0.7 + crack * 0.4, 0, 0.9)
    ro = np.clip(0.82 + fine * 0.12, 0, 1)
    save_set(name, bc, h, 1.6, ao, ro, 0.0)


def gen_foil(name="T_Foil", n=1024, seed=31):
    h = np.zeros((n, n))
    for i, (b, w) in enumerate([(2.0, 1.0), (1.6, 0.6), (1.2, 0.35)]):
        h += np.abs(fbm(n, b, seed + i, lo=2 + i * 4) - 0.5) * 2 * w
    h = norm01(h)
    seam = np.zeros((n, n)); seam[::256, :] = 1; seam[:, ::512] = 1
    seam = np.clip(blur(seam, 1.5) * 3, 0, 1)
    low = fbm(n, 2.5, seed + 5)
    bc = mix(col((0.78, 0.52, 0.16), n), np.array([0.95, 0.74, 0.30]), h)
    bc = mix(bc, bc * 0.45, seam * 0.7)
    d = sstep(low, 0.55, 0.9) * 0.5
    bc = mix(bc, np.array(DUST), d * 0.6)
    save_set(name, bc, h * 22 - seam * 5, 2.4, 1 - seam * 0.4 - (1 - h) * 0.2, np.clip(0.28 + d * 0.5 + (1 - h) * 0.1, 0, 1), np.clip(1 - d, 0, 1))


def gen_fabric(name, color, seed, n=1024, weave=160, ribs=4, diag=False, dust=0.4):
    y, x = np.mgrid[0:n, 0:n] / n
    if diag:
        w = np.sin(2 * np.pi * weave * (x + y) / 2) * np.sin(2 * np.pi * weave * (x - y) / 2)
    else:
        w = np.sin(2 * np.pi * weave * x) * np.sin(2 * np.pi * weave * y)
    w = w * 0.5 + 0.5
    wr = fbm(n, 2.6, seed)
    wr2 = 1 - np.abs(2 * fbm(n, 2.2, seed + 1, lo=3) - 1)
    seam = np.zeros((n, n))
    if ribs:
        st = n // ribs
        for k in range(ribs):
            seam[k * st + 6: k * st + 9, :] = 1
            seam[k * st - 9 + n * (k == 0): (k * st - 6 + n * (k == 0)), :] = 1
    seam = np.clip(blur(seam, 0.8) * 1.5, 0, 1)
    low = fbm(n, 2.4, seed + 2)
    d = sstep(low, 0.45, 0.9) * dust
    bc = col(color, n) * (0.86 + 0.14 * w[:, :, None]) * (0.9 + 0.2 * wr[:, :, None])
    bc = mix(bc, bc * 0.55, seam)
    bc = mix(bc, np.array(DUST), d * 0.75)
    h = w * 1.2 + wr * 14 + wr2 * 5 - seam * 3
    save_set(name, bc, h, 2.0, 1 - seam * 0.4 - (1 - wr2) * 0.1, np.clip(0.86 + d * 0.1, 0, 1), 0.0)


def gen_crate(name="T_CratePlastic", n=1024, seed=41, color=(0.30, 0.33, 0.27)):
    y, x = np.mgrid[0:n, 0:n] / n
    rib = sstep(np.sin(2 * np.pi * 8 * y), -0.3, 0.3)
    grain = fbm(n, 1.0, seed, lo=40)
    low = fbm(n, 2.5, seed + 1)
    sc = np.clip(blur(scratches(n, 130, seed + 2, 200), 0.7) * 2.0, 0, 1)
    d = sstep(low, 0.5, 0.9) * 0.5 + (1 - rib) * 0.12
    bc = col(color, n) * (0.9 + 0.12 * rib[:, :, None]) * (0.92 + 0.16 * grain[:, :, None])
    bc = mix(bc, np.array(color) * 1.9, sc * 0.6)
    bc = mix(bc, np.array(DUST), np.clip(d, 0, 1) * 0.65)
    h = rib * 6 + grain * 0.8 - sc * 0.8
    save_set(name, bc, h, 2.2, 0.75 + 0.25 * rib, np.clip(0.55 + d * 0.3 + sc * 0.1, 0, 1), 0.0)


def gen_scorched(name="T_Scorched", n=1024, seed=51):
    cells = 8
    y, x = np.mgrid[0:n, 0:n] / n
    row = np.floor(y * cells)
    xo = (x * cells + 0.5 * (row % 2)) % 1.0
    yo = (y * cells) % 1.0
    e = np.minimum(np.minimum(xo, 1 - xo), np.minimum(yo, 1 - yo))
    groove = 1 - sstep(e, 0.0, 0.035)
    rng = np.random.default_rng(seed)
    tid = (np.floor(x * cells + 0.5 * (row % 2)) % cells + row * cells).astype(int)
    tint = rng.random(cells * cells + cells)[tid % (cells * cells)]
    a = fbm(n, 2.3, seed + 1)
    streak = norm01(blur(fbm(n, 1.4, seed + 2, lo=6), 80, 1.5))
    fine = fbm(n, 1.2, seed + 3, lo=20)
    char = np.array([0.055, 0.05, 0.048]); rust = np.array([0.24, 0.12, 0.065]); ash = np.array([0.36, 0.33, 0.30])
    bc = mix(col(char, n), rust, sstep(a, 0.45, 0.8) * 0.8)
    bc = mix(bc, ash, sstep(streak, 0.6, 0.95) * 0.5)
    bc = bc * (0.75 + 0.5 * tint[:, :, None]) * (0.8 + 0.4 * fine[:, :, None])
    bc = mix(bc, np.array([0.02, 0.02, 0.02]), groove * 0.9)
    h = -groove * 4 + fine * 2.5 + tint * 1.2 + a * 3
    save_set(name, bc, h, 2.4, 1 - groove * 0.6, np.clip(0.8 + fine * 0.15, 0, 1), 0.0)


def gen_padding(name="T_Padding", n=1024, seed=61):
    y, x = np.mgrid[0:n, 0:n] / n
    f = 6
    pil = np.abs(np.sin(np.pi * f * x) * np.sin(np.pi * f * y)) ** 0.45
    stitch = 1 - sstep(np.minimum(np.abs(np.sin(np.pi * f * x)), np.abs(np.sin(np.pi * f * y))), 0.0, 0.06)
    wr = fbm(n, 2.2, seed)
    weave = (np.sin(2 * np.pi * 200 * x) * np.sin(2 * np.pi * 200 * y)) * 0.5 + 0.5
    low = fbm(n, 2.5, seed + 1)
    bc = col((0.74, 0.74, 0.70), n) * (0.82 + 0.18 * pil[:, :, None]) * (0.95 + 0.05 * weave[:, :, None])
    bc = mix(bc, np.array([0.30, 0.30, 0.29]), stitch * 0.7)
    bc = mix(bc, np.array([0.55, 0.50, 0.44]), sstep(low, 0.55, 0.9) * 0.35)
    h = pil * 16 + wr * 4 + weave * 0.6
    save_set(name, bc, h, 2.2, 0.55 + 0.45 * pil, 0.88, 0.0)


def gen_solar(name="T_SolarCell", n=1024, seed=71):
    cells = 8
    y, x = np.mgrid[0:n, 0:n] / n
    cx = (x * cells) % 1.0; cy = (y * cells) % 1.0
    e = np.minimum(np.minimum(cx, 1 - cx), np.minimum(cy, 1 - cy))
    corner = (np.abs(cx - 0.5) + np.abs(cy - 0.5)) > 0.90
    gap = ((e < 0.03) | corner).astype(float)
    bus = ((np.abs(((cx * 3) % 1.0) - 0.5) < 0.035) & (gap < 0.5)).astype(float)
    fing = ((np.abs(((cy * 24) % 1.0) - 0.5) < 0.10) & (gap < 0.5)).astype(float)
    rng = np.random.default_rng(seed)
    tint = rng.random((cells, cells))[(y * cells).astype(int) % cells, (x * cells).astype(int) % cells]
    low = fbm(n, 2.5, seed + 1)
    bc = col((0.018, 0.035, 0.11), n) * (0.7 + 0.7 * tint[:, :, None])
    bc = mix(bc, np.array([0.10, 0.14, 0.26]), fing * 0.35)
    bc = mix(bc, np.array([0.62, 0.64, 0.66]), bus)
    bc = mix(bc, np.array([0.72, 0.72, 0.70]), gap)
    d = sstep(low, 0.4, 0.85) * 0.55
    bc = mix(bc, np.array(DUST), d * 0.6)
    h = -gap * 2 + bus * 0.6
    save_set(name, bc, blur(h, 0.7), 2.0, 1 - gap * 0.3, np.clip(0.12 + d * 0.6 + gap * 0.4, 0, 1), np.clip(0.4 + bus * 0.5 - gap * 0.4 - d * 0.3, 0, 1))


def gen_glass(name="T_Glass", n=1024, seed=81):
    low = fbm(n, 2.4, seed)
    sm = sstep(fbm(n, 2.0, seed + 1, lo=3), 0.55, 0.85)
    sc = np.clip(blur(scratches(n, 120, seed + 2, 200), 0.6) * 2, 0, 1)
    d = np.clip(sstep(low, 0.5, 0.9) * 0.6 + sm * 0.3, 0, 1)
    bc = mix(col((0.62, 0.78, 0.84), n), np.array(DUST) * 1.2, d * 0.6)
    bc = mix(bc, np.array([0.9, 0.9, 0.9]), sc * 0.4)
    save_set(name, bc, -sc * 0.5 + low * 0.4, 1.0, 1.0, np.clip(0.06 + d * 0.4 + sc * 0.3, 0, 1), 0.0)


def gen_hazard(name="T_Hazard", n=1024, seed=91):
    y, x = np.mgrid[0:n, 0:n] / n
    s = (((x + y) * 4) % 1.0 < 0.5).astype(float)
    s = np.clip(blur(s, 0.8), 0, 1)
    sc = np.clip(blur(scratches(n, 500, seed, 160), 0.7) * 2.2, 0, 1) * sstep(fbm(n, 2, seed + 1), 0.3, 0.7)
    chips = sstep(fbm(n, 1.8, seed + 2, lo=6), 0.72, 0.78)
    wear = np.clip(sc + chips, 0, 1)
    low = fbm(n, 2.5, seed + 3)
    bc = mix(col((0.06, 0.06, 0.06), n), np.array([0.88, 0.66, 0.05]), s)
    bc = mix(bc, np.array([0.45, 0.45, 0.46]), wear)
    d = sstep(low, 0.5, 0.9) * 0.45
    bc = mix(bc, np.array(DUST), d * 0.7)
    save_set(name, bc, -wear * 1.2 + fbm(n, 1.2, seed + 4, lo=20) * 0.3, 2.0, 1.0, np.clip(0.5 + d * 0.3 - wear * 0.15, 0, 1), wear * 0.9 * (1 - d))


def gen_rubber(name="T_Rubber", n=1024, seed=101):
    y, x = np.mgrid[0:n, 0:n] / n
    # u = around the tyre, v = across. chevron lugs
    v = np.abs(((y * 2) % 1.0) - 0.5) * 2
    ph = (x * 8 + v * 0.9) % 1.0
    lug = sstep(ph, 0.08, 0.14) * (1 - sstep(ph, 0.62, 0.68))
    rib = 1 - sstep(np.abs(((y * 2) % 1.0) - 0.5), 0.0, 0.03)
    lug = np.clip(lug * (1 - rib * 0.0), 0, 1)
    fine = fbm(n, 1.2, seed, lo=30)
    low = fbm(n, 2.5, seed + 1)
    d = np.clip(sstep(low, 0.4, 0.8) * 0.5 + (1 - lug) * 0.55, 0, 1)
    bc = col((0.045, 0.045, 0.048), n) * (0.8 + 0.5 * fine[:, :, None]) * (0.7 + 0.3 * lug[:, :, None])
    bc = mix(bc, np.array(DUST) * 0.9, d * 0.6)
    save_set(name, bc, lug * 9 + fine * 1.0, 2.2, 0.5 + 0.5 * lug, np.clip(0.8 + d * 0.15, 0, 1), 0.0)


def gen_treadplate(name="T_TreadPlate", n=1024, seed=111):
    y, x = np.mgrid[0:n, 0:n] / n
    f = 16
    u = (x + y) * f; w = (x - y) * f
    cu = (u % 1.0) - 0.5; cw = (w % 1.0) - 0.5
    par = (np.floor(u) + np.floor(w)) % 2
    a = np.where(par > 0, cu, cw); b = np.where(par > 0, cw, cu)
    dia = np.clip(1 - np.sqrt((a / 0.42) ** 2 + (b / 0.12) ** 2), 0, 1) ** 0.5
    rng = np.random.default_rng(seed)
    brush = norm01(blur(rng.random((n, n)), 30, 0.7))
    low = fbm(n, 2.5, seed + 1)
    d = np.clip(sstep(low, 0.4, 0.85) * 0.6 + (1 - sstep(dia, 0, 0.3)) * 0.3, 0, 1)
    bc = col((0.36, 0.37, 0.38), n) * (0.85 + 0.3 * brush[:, :, None]) * (0.85 + 0.3 * dia[:, :, None])
    bc = mix(bc, np.array(DUST), d * 0.65)
    save_set(name, bc, dia * 7 + brush * 0.3, 2.2, 0.7 + 0.3 * dia, np.clip(0.4 + d * 0.45 - dia * 0.1, 0, 1), np.clip(1 - d * 0.9, 0, 1))


def gen_screen(name="T_Screen", n=512, seed=121):
    rng = np.random.default_rng(seed)
    bc = col((0.01, 0.03, 0.04), n)
    y, x = np.mgrid[0:n, 0:n] / n
    grid = ((x * 16) % 1.0 < 0.04) | ((y * 16) % 1.0 < 0.04)
    bc = mix(bc, np.array([0.03, 0.10, 0.11]), grid.astype(float))
    green = np.array([0.15, 0.95, 0.45]); cyan = np.array([0.2, 0.8, 1.0]); amber = np.array([1.0, 0.62, 0.08])
    # bar graph
    for i in range(10):
        hgt = rng.uniform(0.08, 0.36)
        m = (x > 0.06 + i * 0.042) & (x < 0.06 + i * 0.042 + 0.028) & (y > 0.92 - hgt) & (y < 0.92)
        bc[m] = amber if hgt > 0.3 else green
    # waveform
    wv = 0.25 + 0.09 * np.sin(x * 40) * np.sin(x * 7 + 1) + 0.03 * np.sin(x * 130)
    m = (np.abs(y - wv) < 0.008) & (x > 0.05) & (x < 0.95)
    bc[m] = cyan
    # gauge
    dx, dy = x - 0.74, y - 0.70
    r = np.sqrt(dx * dx + dy * dy); ang = np.arctan2(dy, dx)
    bc[(np.abs(r - 0.18) < 0.012)] = cyan * 0.6
    bc[(np.abs(r - 0.18) < 0.012) & (ang < -0.4)] = green
    bc[(r < 0.15) & (np.abs(ang + 0.9) < 0.04)] = amber
    # status blocks
    for i in range(6):
        m = (x > 0.52 + i * 0.07) & (x < 0.57 + i * 0.07) & (y > 0.42) & (y < 0.46)
        bc[m] = green if rng.random() > 0.3 else amber
    frame = (x < 0.02) | (x > 0.98) | (y < 0.02) | (y > 0.98)
    bc[frame] = (0.02, 0.02, 0.02)
    save_set(name, bc, np.zeros((n, n)), 1.0, 1.0, 0.25, 0.0)


def gen_lamp(name="T_Lamp", n=256, seed=131):
    y, x = np.mgrid[0:n, 0:n] / n
    lens = np.abs(np.sin(np.pi * 8 * x))
    bc = col((1.0, 0.93, 0.78), n) * (0.8 + 0.2 * lens[:, :, None])
    save_set(name, bc, lens * 4, 2.0, 1.0, 0.3, 0.0)


# name -> (generator, kwargs)
def generate_all(force=False):
    jobs = [
        ("T_PaintWhite", lambda: gen_paint("T_PaintWhite", (0.83, 0.83, 0.81), 1)),
        ("T_PaintGrey", lambda: gen_paint("T_PaintGrey", (0.40, 0.42, 0.44), 2, min_px=120)),
        ("T_PaintOrange", lambda: gen_paint("T_PaintOrange", (0.80, 0.30, 0.05), 3, min_px=250, scr=200)),
        ("T_DarkMetal", lambda: gen_metal("T_DarkMetal", (0.105, 0.11, 0.118), 4)),
        ("T_Steel", lambda: gen_metal("T_Steel", (0.56, 0.57, 0.585), 5, rough=0.34, wear_col=(0.75, 0.75, 0.76), dust=0.3)),
        ("T_Regolith", gen_regolith),
        ("T_Rock", gen_rock),
        ("T_Foil", gen_foil),
        ("T_Fabric", lambda: gen_fabric("T_Fabric", (0.74, 0.72, 0.66), 6)),
        ("T_Strap", lambda: gen_fabric("T_Strap", (0.78, 0.47, 0.07), 7, weave=96, ribs=8, diag=True, dust=0.3)),
        ("T_CratePlastic", gen_crate),
        ("T_Scorched", gen_scorched),
        ("T_Padding", gen_padding),
        ("T_SolarCell", gen_solar),
        ("T_Glass", gen_glass),
        ("T_Hazard", gen_hazard),
        ("T_Rubber", gen_rubber),
        ("T_TreadPlate", gen_treadplate),
        ("T_Screen", gen_screen),
        ("T_Lamp", gen_lamp),
    ]
    for name, fn in jobs:
        if force or not os.path.exists(os.path.join(TEX_DIR, name + "_ORM.png")):
            fn()
            print("texture", name)


if __name__ == "__main__":
    generate_all(force=True)
