"""MegaJam2026 hub + drill assets: SM_DrillBase, SM_DrillHead, SM_HubPile,
SM_Greenhouse, SM_SolarArray, SM_Quarters. Blender 5.2 headless, deterministic."""
import math, os, sys, random
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mjlib import *


# ------------------------------------------------------------------ local helpers
class Grp:
    """Sub-assembly: parts are placed in local coords, then the group transform is applied."""

    def __init__(self, A, loc=(0, 0, 0), rot=(0, 0, 0)):
        self.A, self.loc, self.rot = A, loc, rot

    def add(self, g, mat, loc=(0, 0, 0), rot=(0, 0, 0), uvs=1.0):
        if len(g.bm.faces) == 0:
            return
        if g.uv is False:
            g.box_uv()
        if tuple(loc) != (0, 0, 0) or tuple(rot) != (0, 0, 0):
            g.tf(loc, rot)
        self.A.add(g, mat, self.loc, self.rot, uvs)


def beam(p0, p1, w=0.08, h=None):
    return sweep([p0, p1], profile=rect_profile(w, h or w))


def tube(p0, p1, r=0.03, segs=8):
    return sweep([p0, p1], r=r, segs=segs)


def strap_loop(x, hy, z0, z1, w=0.06):
    """Flat strap loop in the YZ plane at x, going up one side, over, down the other."""
    path = fillet([(x, -hy, z0), (x, -hy, z1), (x, hy, z1), (x, hy, z0)], 0.04, 3)
    return sweep(path, profile=rect_profile(0.008, w), up=(1, 0, 0))


def lattice(G, cx, cy, z0, z1, w, n, mat="M_DarkMetal", post=0.08, br=0.045):
    h = w / 2
    cs = [(cx - h, cy - h), (cx + h, cy - h), (cx + h, cy + h), (cx - h, cy + h)]
    for (x, y) in cs:
        G.add(beam((x, y, z0), (x, y, z1), post), mat)
    for k in range(n + 1):
        z = z0 + (z1 - z0) * k / n
        zn = z0 + (z1 - z0) * (k + 1) / n
        for i in range(4):
            a, b = cs[i], cs[(i + 1) % 4]
            G.add(beam((a[0], a[1], z), (b[0], b[1], z), br), mat)
            if k < n:
                if (k + i) % 2:
                    a, b = b, a
                G.add(beam((a[0], a[1], z), (b[0], b[1], zn), br * 0.8), mat)


def flight(r_in, r_out, pitch, turns, thick, n_per=16):
    """Helical auger flighting around Z starting at z=0 (closed solid ribbon)."""
    g = Geo()
    bm = g.bm
    uv = g.uvl()
    N = int(turns * n_per)
    rings = []
    for i in range(N + 1):
        a = 2 * math.pi * i / n_per
        z = pitch * i / n_per
        c, s = math.cos(a), math.sin(a)
        prof = [(r_in, z - thick * 1.2), (r_out, z - thick * 0.4), (r_out, z + thick * 0.4), (r_in, z + thick * 1.2)]
        rings.append([bm.verts.new((r * c, r * s, zz)) for r, zz in prof])
    per = [0, r_out - r_in, r_out - r_in + thick, 2 * (r_out - r_in) + thick, 2 * (r_out - r_in) + 3 * thick]
    step = 2 * math.pi * (r_in + r_out) / 2 / n_per
    for i in range(N):
        A_, B_ = rings[i], rings[i + 1]
        for k in range(4):
            k2 = (k + 1) % 4
            f = bm.faces.new([A_[k], A_[k2], B_[k2], B_[k]])
            for l, q in zip(f.loops, [(per[k], i * step), (per[k + 1], i * step), (per[k + 1], (i + 1) * step), (per[k], (i + 1) * step)]):
                l[uv].uv = q
    for rg in (rings[0], rings[-1]):
        f = bm.faces.new(rg)
        for l in f.loops:
            l[uv].uv = (l.vert.co.x, l.vert.co.z)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    g.uv = True
    return g


def pallet(G, sx, sy, loc=(0, 0, 0)):
    """Skid pallet, top at z=0.15."""
    x, y, z = loc
    for yy in (-sy / 2 + 0.07, 0, sy / 2 - 0.07):
        G.add(box(sx, 0.12, 0.10, 0.012, base=True), "M_DarkMetal", (x, y + yy, z))
    n = max(2, int(sx / 0.24))
    for i in range(n):
        xx = -sx / 2 + 0.09 + i * (sx - 0.18) / (n - 1)
        G.add(box(0.17, sy, 0.05, 0.008, base=True), "M_PaintGrey", (x + xx, y, z + 0.10))


def crate(G, sx, sy, sz, loc=(0, 0, 0), mat="M_CratePlastic", straps=True):
    x, y, z = loc
    hb = sz * 0.78
    G.add(box(sx, sy, hb, 0.03, base=True), mat, (x, y, z))
    G.add(box(sx - 0.04, sy - 0.04, 0.04, base=True), "M_DarkMetal", (x, y, z + hb - 0.01))
    G.add(box(sx + 0.03, sy + 0.03, sz - hb - 0.02, 0.025, base=True), mat, (x, y, z + hb + 0.02))
    for ax in (-1, 1):
        for ay in (-1, 1):
            G.add(box(0.09, 0.09, hb - 0.02, 0.015, base=True), "M_DarkMetal",
                  (x + ax * (sx / 2 - 0.03), y + ay * (sy / 2 - 0.03), z))
        ny = max(1, int(sy / 0.45))
        for j in range(ny):
            yy = -sy / 2 + sy * (j + 1) / (ny + 1)
            G.add(box(0.03, 0.07, hb * 0.8, 0.008, base=True), mat, (x + ax * (sx / 2 + 0.008), y + yy, z + hb * 0.1))
        # latches
        G.add(box(0.025, 0.08, 0.12, 0.006), "M_Steel", (x + ax * (sx / 2 + 0.012), y, z + hb + 0.01), uvs=3)
    nx = max(1, int(sx / 0.45))
    for ay in (-1, 1):
        for j in range(nx):
            xx = -sx / 2 + sx * (j + 1) / (nx + 1)
            G.add(box(0.07, 0.03, hb * 0.8, 0.008, base=True), mat, (x + xx, y + ay * (sy / 2 + 0.008), z + hb * 0.1))
        G.add(box(0.22, 0.02, 0.05, 0.006), "M_Steel", (x, y + ay * (sy / 2 + 0.03), z + hb * 0.62), uvs=3)
    if straps:
        for xx in (-sx * 0.3, sx * 0.3):
            G.add(strap_loop(x + xx, sy / 2 + 0.035, z, z + sz + 0.012).tf(loc=(0, y, 0)), "M_Strap")
            G.add(box(0.09, 0.07, 0.025, 0.006), "M_Steel", (x + xx, y - sy * 0.2, z + sz + 0.02), uvs=3)


def bottle(G, loc, r=0.11, L=1.3, mat="M_PaintWhite"):
    """Upright gas bottle."""
    p = [(0, 0), (r * 0.8, 0), (r, r * 0.3), (r, L - r), (r * 0.8, L - r * 0.4), (r * 0.35, L - r * 0.1), (r * 0.35, L), (0, L)]
    G.add(lathe(p, 14, closed=False), mat, loc)
    G.add(ring(r + 0.008, r - 0.002, 0.04, 14), "M_DarkMetal", (loc[0], loc[1], loc[2] + L * 0.3))
    G.add(ring(r + 0.008, r - 0.002, 0.04, 14), "M_DarkMetal", (loc[0], loc[1], loc[2] + L * 0.7))
    G.add(cyl(r * 0.45, 0.10, 10, bevel=0.01), "M_PaintOrange", (loc[0], loc[1], loc[2] + L), uvs=2)


def bolt_circle(G, n, R, z, r=0.018, h=0.03, mat="M_Steel"):
    for i in range(n):
        a = 2 * math.pi * i / n
        G.add(cyl(r, h, 6), mat, (R * math.cos(a), R * math.sin(a), z), uvs=3)


# ================================================================== SM_DrillBase
@asset("Places")
def SM_DrillBase(A):
    G = Grp(A)
    DECK = 0.40
    # --- skids with upturned ends + cross beams
    for y in (-1.2, 1.2):
        sk = prism([(-1.95, 0.14), (-1.75, 0.0), (1.75, 0.0), (1.95, 0.14), (1.95, 0.26), (-1.95, 0.26)], 0.30, 0.02)
        G.add(sk, "M_PaintOrange", (0, y, 0))
        G.add(box(3.3, 0.32, 0.03, base=True), "M_DarkMetal", (0, y, -0.0))  # wear shoe
    for x in (-1.55, -0.62, 0.62, 1.55):
        G.add(box(0.18, 2.5, 0.16, 0.015, base=True), "M_DarkMetal", (x, 0, 0.19))
    for y in (-0.62, 0.62):
        G.add(box(3.2, 0.14, 0.12, 0.012, base=True), "M_DarkMetal", (0, y, 0.22))
    # --- deck (hole 0.9 x 0.9 on the drill axis)
    for (cx, cy, sx, sy) in ((-1.175, 0, 1.45, 2.7), (1.175, 0, 1.45, 2.7), (0, 0.9, 0.9, 0.9), (0, -0.9, 0.9, 0.9)):
        G.add(box(sx, sy, 0.05, 0.008), "M_TreadPlate", (cx, cy, DECK - 0.025))
    # deck edge kerb
    for y in (-1.36, 1.36):
        G.add(box(3.8, 0.05, 0.10, 0.008, base=True), "M_PaintOrange", (0, y, DECK - 0.05))
    for x in (-1.92, 1.92):
        G.add(box(0.05, 2.75, 0.10, 0.008, base=True), "M_PaintOrange", (x, 0, DECK - 0.05))
    # hazard frame + guide collar around the hole
    for (cx, cy, sx, sy) in ((0, 0.52, 1.2, 0.14), (0, -0.52, 1.2, 0.14), (0.52, 0, 0.14, 0.9), (-0.52, 0, 0.14, 0.9)):
        G.add(box(sx, sy, 0.012, base=True), "M_Hazard", (cx, cy, DECK))
    G.add(ring(0.44, 0.29, 0.14, 24, bevel=0.02), "M_PaintOrange", (0, 0, DECK - 0.02))
    G.add(ring(0.34, 0.27, 0.22, 24, bevel=0.01), "M_Steel", (0, 0, DECK - 0.14))
    bolt_circle(G, 8, 0.39, DECK + 0.12)
    # --- outriggers
    for ax in (-1, 1):
        for ay in (-1, 1):
            p0 = (ax * 1.45, ay * 1.3, 0.30)
            p1 = (ax * 1.85, ay * 1.85, 0.30)
            G.add(beam(p0, p1, 0.16, 0.16), "M_PaintOrange")
            G.add(beam((ax * 1.1, ay * 1.3, 0.3), p1, 0.07), "M_DarkMetal")
            G.add(box(0.26, 0.26, 0.42, 0.03, base=True), "M_PaintGrey", (p1[0], p1[1], 0.22), (0, 0, 45))
            G.add(cyl(0.07, 0.36, 12), "M_Steel", (p1[0], p1[1], 0.05))
            G.add(cyl(0.05, 0.25, 10, bevel=0.008), "M_DarkMetal", (p1[0], p1[1], 0.64))
            G.add(lathe([(0, 0), (0.24, 0), (0.26, 0.03), (0.12, 0.08), (0, 0.08)], 16, closed=False), "M_DarkMetal", (p1[0], p1[1], 0))
            G.add(box(0.10, 0.012, 0.20), "M_Hazard", (p1[0] + ax * 0.095, p1[1] + ay * 0.095, 0.45), (0, 0, 45 * ax * ay + 90))
    # --- lattice mast behind the drill axis
    MX = -0.90
    lattice(G, MX, 0, DECK, 6.9, 0.62, 9, post=0.09, br=0.05)
    G.add(box(0.9, 0.9, 0.06, 0.01, base=True), "M_DarkMetal", (MX, 0, DECK))
    # guide rails on the mast front face
    for y in (-0.22, 0.22):
        G.add(box(0.06, 0.07, 6.3, 0.008, base=True), "M_Steel", (MX + 0.36, y, DECK + 0.1))
    # rack (teeth) between rails
    for i in range(30):
        G.add(box(0.05, 0.10, 0.07, 0.0, base=True), "M_DarkMetal", (MX + 0.33, 0, 0.7 + i * 0.2))
    # back stays
    for ay in (-1, 1):
        G.add(tube((MX - 0.3, ay * 0.3, 4.6), (-1.85, ay * 1.15, DECK), 0.045), "M_PaintOrange")
        G.add(box(0.2, 0.2, 0.06, 0.01, base=True), "M_DarkMetal", (-1.83, ay * 1.15, DECK))
    # ladder on the mast -Y face
    for i in range(20):
        G.add(tube((MX - 0.18, -0.36, 0.8 + i * 0.3), (MX + 0.18, -0.36, 0.8 + i * 0.3), 0.014, 6), "M_Steel")
    for x in (MX - 0.18, MX + 0.18):
        G.add(tube((x, -0.36, 0.6), (x, -0.36, 6.7), 0.02, 6), "M_Steel")
    # --- crown block
    G.add(box(1.35, 0.72, 0.22, 0.03, base=True), "M_PaintOrange", (MX + 0.42, 0, 6.9))
    for y in (-0.16, 0.16):
        G.add(box(0.5, 0.04, 0.42, 0.01, base=True), "M_DarkMetal", (0, y, 7.1))
    G.add(cyl(0.24, 0.10, 20, bevel=0.015), "M_Steel", (0.0, 0.05, 7.30), (90, 0, 0))
    G.add(cyl(0.05, 0.40, 8), "M_DarkMetal", (0.0, 0.20, 7.30), (90, 0, 0))
    G.add(tube((0.0, 0, 6.32), (0.0, 0, 7.1), 0.016, 6), "M_DarkMetal")   # hoist cable (above the head)
    G.add(tube((MX - 0.1, 0, 7.12), (-0.24, 0, 7.36), 0.016, 6), "M_DarkMetal")
    G.add(cyl(0.16, 0.2, 14, bevel=0.02), "M_PaintGrey", (MX - 0.1, 0.1, 7.12), (90, 0, 0))  # winch drum
    G.add(cyl(0.02, 0.9, 6), "M_Steel", (MX - 0.25, 0.28, 7.12))  # mast-top whip
    G.add(cyl(0.05, 0.08, 10, bevel=0.01), "M_Lamp", (MX - 0.25, -0.28, 7.14))
    G.add(cyl(0.065, 0.03, 10), "M_DarkMetal", (MX - 0.25, -0.28, 7.12))
    for ay in (-1, 1):  # work lights on the crown aimed down
        G.add(box(0.16, 0.12, 0.10, 0.015), "M_DarkMetal", (0.25, ay * 0.42, 6.86), (0, 25, 0))
        G.add(box(0.012, 0.09, 0.07), "M_Lamp", (0.325, ay * 0.42, 6.825), (0, 25, 0))
    # --- top-drive carriage: spindle bottom face at z=5.6 on the axis
    G.add(box(0.10, 0.62, 0.85, 0.015, base=True), "M_DarkMetal", (MX + 0.44, 0, 5.55))
    for y in (-0.22, 0.22):
        for z in (5.65, 6.3):
            G.add(box(0.12, 0.14, 0.12, 0.015), "M_Steel", (MX + 0.38, y, z))
    G.add(box(0.48, 0.42, 0.34, 0.03, base=True), "M_PaintOrange", (-0.24, 0, 5.86))
    G.add(prism([(0, 0), (0.4, 0), (0, -0.28)], 0.06, 0.0), "M_DarkMetal", (-0.44, 0.17, 5.86))
    G.add(prism([(0, 0), (0.4, 0), (0, -0.28)], 0.06, 0.0), "M_DarkMetal", (-0.44, -0.17, 5.86))
    G.add(cyl(0.27, 0.46, 20, bevel=0.03), "M_PaintOrange", (0, 0, 5.80))
    G.add(ring(0.285, 0.26, 0.05, 20), "M_DarkMetal", (0, 0, 5.92))
    G.add(ring(0.285, 0.26, 0.05, 20), "M_DarkMetal", (0, 0, 6.10))
    G.add(cyl(0.17, 0.12, 16, bevel=0.015), "M_DarkMetal", (0, 0, 5.69))
    G.add(cyl(0.12, 0.10, 16, bevel=0.01), "M_Steel", (0, 0, 5.60))   # spindle: head attaches under this (z=5.6)
    for ay in (-1, 1):
        G.add(cyl(0.085, 0.26, 12, bevel=0.012), "M_PaintGrey", (0.0, ay * 0.15, 6.26))
        G.add(pipe([(0.0, ay * 0.15, 6.5), (0.0, ay * 0.15, 6.62), (-0.35, ay * 0.3, 6.62), (MX + 0.3, ay * 0.3, 6.2),
                    (MX + 0.3, ay * 0.3, 4.9)], 0.02, 0.12, 6), "M_Rubber")
    # --- power unit on the +Y deck
    P = Grp(A, (-0.95, 0.88, DECK))
    P.add(box(1.5, 0.72, 0.85, 0.035, base=True), "M_PaintGrey")
    P.add(box(1.54, 0.76, 0.07, 0.02, base=True), "M_PaintOrange", (0, 0, 0.85))
    P.add(box(1.56, 0.78, 0.06, 0.012, base=True), "M_DarkMetal", (0, 0, -0.0))
    for i in range(7):  # louvres on +Y face
        P.add(box(0.8, 0.03, 0.05, 0.0), "M_DarkMetal", (-0.25, 0.365, 0.2 + i * 0.085), (25, 0, 0))
    P.add(box(0.9, 0.02, 0.68, 0.006), "M_DarkMetal", (-0.25, 0.356, 0.45))
    P.add(box(0.36, 0.02, 0.5, 0.008), "M_PaintWhite", (0.48, 0.366, 0.45))      # access door
    P.add(box(0.03, 0.03, 0.14, 0.008), "M_Steel", (0.36, 0.385, 0.45), uvs=3)
    P.add(box(0.3, 0.008, 0.1), "M_Hazard", (0.48, 0.378, 0.78))
    # radiator fan on +X face
    P.add(ring(0.30, 0.25, 0.08, 20, bevel=0.01), "M_DarkMetal", (0.75, 0, 0.45), (0, 90, 0))
    P.add(cyl(0.07, 0.07, 10), "M_Steel", (0.75, 0, 0.45), (0, 90, 0))
    for i in range(6):
        P.add(box(0.012, 0.24, 0.07), "M_Steel", (0.79, 0.14 * math.cos(i * math.pi / 3), 0.45 + 0.14 * math.sin(i * math.pi / 3)), (i * 60 + 0, 0, 0))
    P.add(cyl(0.25, 0.01, 20), "M_DarkMetal", (0.752, 0, 0.45), (0, 90, 0))
    # exhaust stack + filter can + lifting eyes
    P.add(pipe([(-0.5, -0.15, 0.9), (-0.5, -0.15, 1.75), (-0.62, -0.15, 1.9)], 0.055, 0.1, 10), "M_Steel")
    P.add(cyl(0.09, 0.3, 12, bevel=0.015), "M_DarkMetal", (-0.5, -0.15, 1.15))
    P.add(cyl(0.13, 0.28, 14, bevel=0.02), "M_PaintWhite", (0.1, 0.1, 0.92))
    P.add(cyl(0.05, 0.06, 8), "M_DarkMetal", (0.1, 0.1, 1.2))
    for sx in (-0.6, 0.6):
        P.add(torus(0.05, 0.014, 12, 6), "M_Steel", (sx, -0.25, 0.97), (90, 0, 0))
    # power-cell bay on the +X end of the unit (socket)
    P.add(box(0.04, 0.34, 0.26, 0.01), "M_DarkMetal", (0.76, -0.0, 0.0 + 0.0), (0, 0, 0)) if False else None
    # hoses power unit -> mast
    for k, y in enumerate((-0.2, -0.05)):
        A.add(pipe([(-0.6 + k * 0.2, 0.6, DECK + 0.3), (-0.6 + k * 0.2, 0.42, DECK + 0.3), (MX + 0.2, 0.36, DECK + 0.6),
                    (MX + 0.2, 0.36, 2.2 + k * 0.5)], 0.025, 0.1, 6), "M_Rubber")
    # --- hydraulic tank on the -Y deck
    T = Grp(A, (-1.0, -0.9, DECK))
    tp = [(0, 0), (0.2, 0.02), (0.3, 0.1), (0.3, 1.2), (0.2, 1.28), (0, 1.3)]
    T.add(lathe(tp, 18, closed=False).tf(loc=(0, 0, -0.65)), "M_PaintWhite", (0, 0, 0.42), (0, 90, 0))
    for x in (-0.4, 0.4):
        T.add(box(0.1, 0.62, 0.22, 0.015, base=True), "M_DarkMetal", (x, 0, 0))
        T.add(ring(0.315, 0.295, 0.06, 18), "M_Steel", (x - 0.03, 0, 0.42), (0, 90, 0))
    T.add(cyl(0.06, 0.08, 10, bevel=0.01), "M_PaintOrange", (0.2, 0, 0.71))
    T.add(box(0.03, 0.012, 0.3, 0.004), "M_Glass", (0.45, -0.295, 0.42))  # sight gauge
    A.add(pipe([(-1.0 + 0.5, -0.9, DECK + 0.72), (-0.5, -0.9, DECK + 0.95), (-0.5, -0.4, DECK + 0.95), (MX + 0.25, -0.34, DECK + 1.3),
                (MX + 0.25, -0.34, 3.0)], 0.022, 0.1, 6), "M_Steel")
    # --- spare drill-rod rack on the -Y front deck
    R = Grp(A, (1.15, -0.98, DECK))
    for x in (-0.5, 0.5):
        R.add(box(0.07, 0.6, 0.06, 0.008, base=True), "M_DarkMetal", (x, 0, 0))
        for y in (-0.27, 0.27):
            R.add(box(0.06, 0.06, 0.5, 0.008, base=True), "M_DarkMetal", (x, y, 0))
    k = 0
    for row, n in enumerate((4, 3)):
        for j in range(n):
            y = -0.195 + j * 0.13 + row * 0.065
            z = 0.12 + row * 0.115
            R.add(cyl(0.058, 1.36, 10, bevel=0.008).tf(loc=(0, 0, -0.68)), "M_Steel", (0, y, z), (0, 90, 0))
            R.add(cyl(0.066, 0.12, 10).tf(loc=(0, 0, -0.06)), "M_PaintOrange", (0.6 if (k % 2) else -0.6, y, z), (0, 90, 0))
            k += 1
    # --- railings (-X edge and +Y front edge)
    def rail(pts, zt=1.0):
        for i, (x, y) in enumerate(pts):
            G.add(tube((x, y, DECK), (x, y, DECK + zt), 0.022, 8), "M_PaintOrange")
        for h in (zt, zt * 0.52):
            G.add(sweep([(x, y, DECK + h) for (x, y) in pts], r=0.022, segs=8), "M_PaintOrange")
    rail([(-1.88, -1.3), (-1.88, -0.45), (-1.88, 0.45), (-1.88, 1.3)])
    rail([(0.35, 1.32), (1.1, 1.32), (1.86, 1.32)])
    # --- control console on the +X edge (panel centre ~z 1.12)
    C = Grp(A, (1.70, 0.0, DECK))
    C.add(box(0.22, 0.30, 0.56, 0.02, base=True), "M_PaintGrey")
    C.add(box(0.34, 0.44, 0.04, 0.01, base=True), "M_DarkMetal")
    head = prism([(-0.19, 0.0), (0.21, 0.0), (0.21, 0.10), (-0.19, 0.30)], 0.66, 0.015)
    C.add(head, "M_PaintOrange", (0, 0, 0.54))
    sl = math.degrees(math.atan2(0.20, 0.40))
    def on_panel(g, mat, u, y, lift=0.0, uvs=3.0, rz=0):
        # u = distance along the slope from its top edge (0..0.447)
        cs, sn = math.cos(math.radians(sl)), math.sin(math.radians(sl))
        x = -0.19 + u * cs + lift * sn
        z = 0.54 + 0.30 - u * sn + lift * cs
        C.add(g, mat, (x, y, z), (0, sl, rz), uvs)
    on_panel(box(0.40, 0.60, 0.012, 0.003), "M_DarkMetal", 0.224, 0, 0.004)
    on_panel(box(0.20, 0.28, 0.008).fit_uv(), "M_Screen", 0.13, -0.13, 0.012)
    on_panel(box(0.23, 0.31, 0.012, 0.003), "M_PaintGrey", 0.13, -0.13, 0.008)
    for i in range(3):
        for j in range(2):
            on_panel(cyl(0.022, 0.02, 10, bevel=0.004), ("M_PaintWhite", "M_PaintOrange", "M_Steel")[i], 0.08 + j * 0.08, 0.08 + i * 0.075, 0.01)
    on_panel(cyl(0.045, 0.035, 14, bevel=0.008), "M_PaintOrange", 0.33, 0.20, 0.01)      # e-stop
    on_panel(ring(0.06, 0.047, 0.012, 14), "M_Hazard", 0.33, 0.20, 0.01)
    for i in range(2):  # levers
        on_panel(box(0.05, 0.03, 0.02, 0.004), "M_Steel", 0.32, -0.02 + i * 0.09, 0.018)
        on_panel(cyl(0.008, 0.10, 6), "M_Steel", 0.32, -0.02 + i * 0.09, 0.02)
        on_panel(cyl(0.02, 0.035, 8, bevel=0.005), "M_Rubber", 0.32, -0.02 + i * 0.09, 0.12)
    on_panel(box(0.07, 0.26, 0.006), "M_Hazard", 0.33, -0.16, 0.011, 1.5)
    # guard hoop + conduit to the mast
    C.add(pipe([(0.23, -0.34, 0.6), (0.30, -0.34, 0.72), (0.30, 0.34, 0.72), (0.23, 0.34, 0.6)], 0.016, 0.05, 8), "M_Steel")
    A.add(pipe([(1.6, 0.12, DECK + 0.1), (1.45, 0.12, DECK + 0.04), (1.0, 0.3, DECK + 0.04), (0.6, 0.62, DECK + 0.04), (-0.2, 0.62, DECK + 0.04)],
               0.022, 0.08, 6), "M_Rubber")
    # step up to the deck in front of the console (+X side)
    for y in (-0.7, 0.7):
        G.add(box(0.30, 0.5, 0.04, 0.008), "M_TreadPlate", (2.08, y, 0.2))
        for yy in (-0.22, 0.22):
            G.add(beam((1.93, y + yy, 0.3), (2.2, y + yy, 0.18), 0.04), "M_DarkMetal")
    A.finish(views=[{"dir": (1.0, 0.85, 0.45)}, {"dir": (-0.8, -1.0, 0.4)}, {"pos": (3.6, -1.2, 1.9), "target": (0.6, 0, 1.0), "lens": 28}])


# ================================================================== SM_DrillHead
@asset("Places")
def SM_DrillHead(A):
    G = Grp(A, (0, 0, -5.0))   # modelled bottom-up 0..5, origin ends at the TOP on the axis
    # bit
    G.add(lathe([(0, 0), (0.05, 0.015), (0.15, 0.10), (0.195, 0.20), (0.195, 0.34), (0.13, 0.44), (0, 0.44)], 18, closed=False), "M_DarkMetal", uvs=2)
    for i in range(3):
        B = Grp(A, (0, 0, -5.0), (0, 0, i * 120))
        bl = prism([(0.02, -0.03), (0.13, 0.0), (0.225, 0.11), (0.225, 0.36), (0.16, 0.42), (0.02, 0.42)], 0.045, 0.006)
        B.add(bl, "M_Steel", uvs=2)
        for (x, z, ang) in ((0.05, -0.02, 0), (0.105, -0.005, -15), (0.16, 0.035, -35), (0.21, 0.09, -50), (0.232, 0.17, -80), (0.232, 0.26, -90)):
            B.add(cyl(0.022, 0.05, 6, r2=0.006).tf(rot=(180, 0, 0)), "M_PaintOrange", (x, 0, z + 0.01), (0, ang, 0), uvs=3)
        for j in range(3):  # junk slot ribs between the blades
            B.add(box(0.03, 0.02, 0.1, 0.004), "M_Steel", (0.0, 0.0, 0.0)) if False else None
    for i in range(3):
        a = math.radians(60 + i * 120)
        G.add(cyl(0.022, 0.03, 8), "M_Steel", (0.15 * math.cos(a), 0.15 * math.sin(a), 0.33), uvs=3)  # nozzles
    # stabiliser sub with flutes
    G.add(cyl(0.125, 0.26, 16, bevel=0.02), "M_PaintOrange", (0, 0, 0.44), uvs=2)
    for i in range(6):
        a = math.radians(i * 60)
        G.add(box(0.03, 0.035, 0.2, 0.008), "M_DarkMetal", (0.13 * math.cos(a), 0.13 * math.sin(a), 0.57), (0, 0, i * 60), uvs=2)
    # shaft, flighting, joints
    G.add(cyl(0.06, 4.15, 12), "M_Steel", (0, 0, 0.68))
    G.add(flight(0.055, 0.175, 0.30, 12.6, 0.014, 16), "M_DarkMetal", (0, 0, 0.78))
    for z in (2.0, 3.3):
        G.add(cyl(0.082, 0.14, 12, bevel=0.012), "M_PaintOrange", (0, 0, z), uvs=2)
        G.add(ring(0.088, 0.07, 0.02, 12), "M_Steel", (0, 0, z + 0.06), uvs=2)
    # top coupling + flange (top face exactly at local z=5.0 -> world 0)
    G.add(cyl(0.10, 0.20, 14, bevel=0.015), "M_PaintOrange", (0, 0, 4.66), uvs=2)
    for i in range(6):
        a = math.radians(i * 60)
        G.add(box(0.02, 0.05, 0.14, 0.004), "M_DarkMetal", (0.1 * math.cos(a), 0.1 * math.sin(a), 4.76), (0, 0, i * 60), uvs=2)
    G.add(cyl(0.165, 0.05, 18, bevel=0.01), "M_Steel", (0, 0, 4.86), uvs=2)
    for i in range(6):
        a = math.radians(30 + i * 60)
        G.add(cyl(0.018, 0.035, 6), "M_DarkMetal", (0.13 * math.cos(a), 0.13 * math.sin(a), 4.90), uvs=3)
    G.add(cyl(0.085, 0.09, 14, bevel=0.01), "M_Steel", (0, 0, 4.91), uvs=2)
    A.finish(views=[{"dir": (1.0, 0.85, 0.3)}, {"pos": (1.1, 0.9, -4.3), "target": (0, 0, -4.6), "lens": 40},
                    {"pos": (1.0, 0.8, 0.5), "target": (0, 0, -0.35), "lens": 40}])


# ================================================================== SM_HubPile
def tarp(sx, sy, sz, seed=0, flare=0.16):
    g = box(sx, sy, sz, 0.06, base=True)
    bmesh.ops.subdivide_edges(g.bm, edges=g.bm.edges, cuts=4, use_grid_fill=True)
    rng = random.Random(seed)
    ph = [rng.uniform(0, 6.28) for _ in range(4)]

    def fn(c):
        t = 1 - max(0.0, min(1.0, c.z / sz))
        a = math.atan2(c.y / sy, c.x / sx)
        w = 0.6 + 0.4 * math.sin(7 * a + ph[0]) + 0.3 * math.sin(13 * a + ph[1])
        k = 1 + flare * t * t * w / max(sx, sy) * 2
        top = 0.03 * math.sin(c.x * 5 + ph[2]) * math.sin(c.y * 4 + ph[3]) * (1 - t)
        return (c.x * k, c.y * k, c.z + top)
    g.deform(fn)
    return g


def roll(G, loc, r=0.5, L=2.6, mat="M_Fabric", rz=0):
    p = [(0, 0.07), (r * 0.25, 0.07), (r * 0.32, 0.0), (r * 0.93, 0.0), (r, 0.06), (r * 1.03, L * 0.28), (r * 0.98, L * 0.5),
         (r * 1.03, L * 0.72), (r, L - 0.06), (r * 0.93, L), (r * 0.32, L), (r * 0.25, L - 0.07), (0, L - 0.07)]
    g = lathe(p, 20, closed=False).tf(loc=(0, 0, -L / 2)).tf(scale=(0.93, 1.0, 1.0))
    R = Grp(G.A, loc, (0, 0, rz))
    R.add(g, mat, rot=(0, 90, 0))
    for t in (-0.32, 0.0, 0.32):
        R.add(ring(r * 1.05, r * 0.99, 0.08, 20).tf(loc=(0, 0, -0.04)).tf(scale=(0.93, 1.0, 1.0)), "M_Strap", (t * L, 0, 0), (0, 90, 0))
        R.add(box(0.1, 0.09, 0.03, 0.006), "M_Steel", (t * L, 0.25 * r, r * 0.93 * 0.98 + 0.03), (-14, 0, 0), uvs=3)
    for sx in (-1, 1):
        R.add(cyl(r * 0.25, 0.05, 12, bevel=0.01).tf(loc=(0, 0, -0.025)), "M_DarkMetal", (sx * (L / 2 - 0.07), 0, 0), (0, 90, 0))


def panel_bundle(G, n=8, sx=2.2, sy=1.15):
    """Stack of folded panels, base at local z=0."""
    t = 0.05
    for i in range(n):
        z = i * (t + 0.022)
        G.add(box(sx, sy, t, 0.008, base=True), "M_PaintWhite", (0, 0, z))
        if i < n - 1:
            G.add(box(sx - 0.1, sy - 0.1, 0.022, base=True), "M_DarkMetal", (0, 0, z + t))
    top = n * (t + 0.022) - 0.022
    G.add(box(sx - 0.08, sy - 0.08, 0.008, base=True), "M_SolarCell", (0, 0, top))
    for ax in (-1, 1):
        for ay in (-1, 1):
            G.add(box(0.14, 0.14, top + 0.03, 0.012, base=True), "M_PaintOrange", (ax * (sx / 2 - 0.045), ay * (sy / 2 - 0.045), -0.01))
    for xx in (-sx * 0.25, sx * 0.25):
        G.add(strap_loop(xx, sy / 2 + 0.012, 0, top + 0.016), "M_Strap")
        G.add(box(0.09, 0.07, 0.025, 0.006), "M_Steel", (xx, 0.2, top + 0.025), uvs=3)
    return top


@asset("Places")
def SM_HubPile(A):
    # ---- centre tall stack (to ~3 m)
    G = Grp(A, (0.3, 0.2, 0), (0, 0, 4))
    pallet(G, 2.3, 1.7)
    crate(G, 2.1, 1.55, 1.05, (0, 0, 0.15))
    G2 = Grp(A, (0.25, 0.25, 1.2), (0, 0, -3))
    crate(G2, 1.8, 1.4, 0.95, (0, 0, 0), mat="M_PaintWhite")
    G3 = Grp(A, (0.15, 0.15, 2.15), (0, 0, 9))
    crate(G3, 1.3, 1.05, 0.78, (0, 0, 0), straps=False)
    G3.add(tarp(1.42, 1.17, 0.5, 3), "M_Fabric", (0, 0, 0.36))
    # ratchet strap over the whole stack
    A.add(sweep(fillet([(0.9, -0.78, 0.15), (0.92, -0.62, 1.22), (0.75, -0.42, 2.14), (0.7, -0.4, 3.0), (0.7, 0.75, 3.0), (0.75, 0.78, 2.14),
                        (0.92, 1.0, 1.22), (0.9, 1.12, 0.15)], 0.05, 3), profile=rect_profile(0.008, 0.06), up=(1, 0, 0)), "M_Strap")
    # ---- left block: two crates + one on top, gas bottle rack
    G = Grp(A, (-2.45, 1.65, 0), (0, 0, -5))
    pallet(G, 2.9, 1.4)
    crate(G, 1.35, 1.25, 0.95, (-0.72, 0, 0.15))
    crate(G, 1.35, 1.25, 0.95, (0.72, 0, 0.15), mat="M_PaintGrey")
    G = Grp(A, (-2.75, 1.6, 1.10), (0, 0, 12))
    crate(G, 1.1, 0.9, 0.7, (0, 0, 0), mat="M_PaintOrange")
    B = Grp(A, (-1.15, 2.55, 0), (0, 0, 8))
    B.add(box(1.0, 0.5, 0.06, 0.01, base=True), "M_DarkMetal")
    for i in range(4):
        bottle(B, (-0.36 + i * 0.24, 0, 0.06), 0.105, 1.35, "M_PaintWhite" if i != 2 else "M_PaintGrey")
    for z in (0.5, 1.05):
        for y in (-0.14, 0.14):
            B.add(box(1.0, 0.03, 0.05, 0.006), "M_DarkMetal", (0, y, z))
    for x in (-0.5, 0.5):
        B.add(box(0.04, 0.34, 1.2, 0.008, base=True), "M_DarkMetal", (x, 0, 0.05))
    # ---- rolled inflatable segments (pyramid of three) on -X/-Y
    Rg = Grp(A)
    roll(Rg, (-2.4, -2.15, 0.48), 0.5, 2.7, "M_Fabric", 3)
    roll(Rg, (-2.4, -1.12, 0.48), 0.5, 2.7, "M_Fabric", -2)
    roll(Rg, (-2.35, -1.64, 1.33), 0.5, 2.5, "M_Foil", 1)
    for x in (-3.3, -1.5):
        for y, s in ((-2.72, 1), (-0.55, -1)):
            A.add(prism([(0, 0), (0.3, 0), (0, 0.22)], 0.3, 0.01).tf(rot=(0, 0, 90 * s)), "M_PaintOrange", (x, y, 0))
    # ---- pallet of struts on +X/-Y
    S = Grp(A, (2.05, -2.2, 0), (0, 0, -4))
    pallet(S, 3.2, 0.95)
    for x in (-1.3, 0.0, 1.3):
        S.add(box(0.07, 0.74, 0.06, 0.006, base=True), "M_DarkMetal", (x, 0, 0.15))
        S.add(box(0.07, 0.74, 0.06, 0.006, base=True), "M_DarkMetal", (x, 0, 0.15 + 0.55))
        for y in (-0.37, 0.37):
            S.add(box(0.07, 0.05, 0.6, 0.006, base=True), "M_DarkMetal", (x, y, 0.15))
    rng = random.Random(5)
    for row in range(4):
        for j in range(5):
            y = -0.26 + j * 0.13
            z = 0.275 + row * 0.115
            L = 3.5 + rng.uniform(-0.08, 0.08)
            S.add(ring(0.055, 0.043, L, 10).tf(loc=(0, 0, -L / 2)), "M_Steel", (rng.uniform(-0.05, 0.05), y, z), (0, 90, 0))
    for x in (-0.65, 0.65):
        S.add(strap_loop(x, 0.4, 0.13, 0.78), "M_Strap")
    # flat-packed truss frames lying on top of the strut pallet
    for k in range(2):
        z = 0.80 + k * 0.07
        for y in (-0.3, 0.3):
            S.add(box(3.0, 0.05, 0.05, 0.006, base=True), "M_PaintOrange", (0.1 * k, y, z))
        for i in range(7):
            x0 = -1.5 + i * 0.5 + 0.1 * k
            S.add(beam((x0, -0.3 if i % 2 else 0.3, z + 0.025), (x0 + 0.5, 0.3 if i % 2 else -0.3, z + 0.025), 0.035), "M_PaintOrange") if i < 6 else None
    # ---- folded panel bundles on +X/+Y
    Pn = Grp(A, (2.75, 1.75, 0), (0, 0, 92))
    pallet(Pn, 2.3, 1.3)
    Pn2 = Grp(A, (2.75, 1.75, 0.15), (0, 0, 92))
    top = panel_bundle(Pn2, 9)
    Pn3 = Grp(A, (2.72, 1.7, 0.15 + top + 0.03), (0, 0, 84))
    panel_bundle(Pn3, 5, 2.0, 1.05)
    # leaning bundle against the centre stack (+X side)
    Pl = Grp(A, (1.78, 0.25, 0.60), (0, -74, 0))
    panel_bundle(Pl, 4, 1.15, 2.0)
    A.add(box(0.3, 2.0, 0.08, 0.01, base=True), "M_DarkMetal", (2.02, 0.25, 0))
    # ---- front (-Y) small goods: two cubes + tarp-covered lump + cable drum
    G = Grp(A, (0.2, -1.75, 0), (0, 0, -8))
    crate(G, 0.9, 0.8, 0.75, (-0.5, 0, 0), straps=False)
    crate(G, 0.9, 0.8, 0.75, (0.5, 0.05, 0), mat="M_PaintGrey", straps=False)
    G = Grp(A, (0.1, -1.7, 0.75), (0, 0, 14))
    crate(G, 0.75, 0.6, 0.5, (0, 0, 0), mat="M_PaintOrange", straps=False)
    A.add(tarp(1.5, 1.2, 0.85, 9, 0.3), "M_Fabric", (-0.75, -2.35 + 0.0, 0), (0, 0, 20)) if False else None
    D = Grp(A, (-0.55, -2.55, 0.45), (0, 0, 15))
    for sx in (-1, 1):
        D.add(cyl(0.45, 0.05, 20, bevel=0.01).tf(loc=(0, 0, -0.025)), "M_PaintGrey", (sx * 0.3, 0, 0), (0, 90, 0))
    D.add(cyl(0.3, 0.56, 18).tf(loc=(0, 0, -0.28)), "M_Rubber", (0, 0, 0), (0, 90, 0), uvs=0.5)
    D.add(cyl(0.07, 0.72, 10).tf(loc=(0, 0, -0.36)), "M_Steel", (0, 0, 0), (0, 90, 0))
    # ---- big tarp-covered lump at the back (-X/+Y far corner filler) and ground sheet
    A.add(tarp(1.5, 1.1, 0.95, 11, 0.35), "M_Fabric", (-0.45, 2.3 - 0.75, 0), (0, 0, -6))
    A.add(strap_loop(0.0, 0.62, 0.3, 0.99, 0.05).tf(loc=(-0.45, 1.55, 0), rot=(0, 0, -6)), "M_Strap")
    # ground anchors / stakes with hazard flags around the pile
    for (x, y) in ((-3.85, -2.85), (3.85, -2.85), (3.9, 2.8), (-3.9, 2.85), (0.0, -2.95), (0.2, 2.95)):
        A.add(cyl(0.025, 0.9, 8), "M_Steel", (x, y, 0))
        A.add(box(0.03, 0.22, 0.16, 0.0), "M_Hazard", (x, y + 0.12, 0.8))
        A.add(cyl(0.07, 0.03, 10), "M_DarkMetal", (x, y, 0))
    A.finish(views=[{"dir": (1.0, 0.85, 0.55)}, {"dir": (-0.9, -1.0, 0.5)}])


# ================================================================== SM_Greenhouse
X_ARC = (90, 0, 90)   # lathe (around Z, a=0..180) -> arch around X, opening downwards


@asset("Places")
def SM_Greenhouse(A):
    R = 2.46
    ZC = 0.5          # arch centre height (knee wall 0.5 m)
    FL = 0.10         # interior floor level
    # base slab, perimeter beam, knee walls
    A.add(box(10.0, 5.0, FL, 0.01, base=True), "M_PaintGrey")
    A.add(box(9.7, 1.2, 0.012, base=True), "M_TreadPlate", (0, 0, FL))
    for y in (-2.5, 2.5):
        A.add(box(10.1, 0.16, 0.5, 0.02, base=True), "M_PaintWhite", (0, y, 0))
        A.add(box(10.14, 0.22, 0.06, 0.01, base=True), "M_DarkMetal", (0, y, 0.47))
        for i in range(9):  # anchor feet
            x = -4.9 + i * 1.225
            A.add(box(0.3, 0.36, 0.06, 0.012, base=True), "M_DarkMetal", (x, y * 1.03, 0))
            A.add(cyl(0.025, 0.1, 6), "M_Steel", (x, y * 1.03 + (0.12 if y > 0 else -0.12), 0.03), uvs=3)
    # ribs
    for i in range(9):
        x = -4.9 + i * 1.225
        w = 0.07 if i in (0, 8) else 0.045
        rib = lathe([(R - 0.05, -w), (R + 0.09, -w), (R + 0.09, w), (R - 0.05, w)], 24, 0, 180)
        A.add(rib, "M_PaintWhite", (x, 0, ZC), X_ARC)
    # glass skin (thin solid)
    A.add(lathe([(R, 0), (R + 0.03, 0), (R + 0.03, 9.8), (R, 9.8)], 24, 0, 180), "M_Glass", (-4.9, 0, ZC), X_ARC)
    # purlins + ridge vent
    for ang in (22, 50, 90, 130, 158):
        a = math.radians(ang)
        y, z = (R + 0.07) * math.cos(a), ZC + (R + 0.07) * math.sin(a)
        A.add(tube((-4.95, y, z), (4.95, y, z), 0.028, 8), "M_DarkMetal")
    for x in (-2.45, 0.0, 2.45):
        A.add(box(0.9, 0.7, 0.10, 0.02, base=True), "M_PaintGrey", (x, 0, ZC + R + 0.05))
        A.add(box(0.7, 0.5, 0.05, 0.01, base=True), "M_DarkMetal", (x, 0, ZC + R + 0.15))
    # ---- end walls
    def end_wall(xw, door):
        s = 1 if xw > 0 else -1
        g = lathe([(0, 0), (R, 0), (R, 0.03), (0, 0.03)], 24, 0, 180).tf(rot=X_ARC).tf(loc=(xw - 0.015, 0, ZC))
        if door:
            g = boolean(g, box(0.5, 1.0, 2.3).tf(loc=(xw, 0, 2.1 - 1.15)))
        A.add(g, "M_Glass")
        if door:
            for y in (-1.5, 1.5):
                A.add(box(0.12, 2.0, 0.5, 0.015, base=True), "M_PaintWhite", (xw, y, 0))
            for y in (-0.55, 0.55):
                A.add(box(0.14, 0.10, 2.05, 0.012, base=True), "M_PaintGrey", (xw, y, FL))
            A.add(box(0.14, 1.2, 0.10, 0.012, base=True), "M_PaintGrey", (xw, 0, 2.1))
            A.add(box(0.16, 1.0, 0.012, base=True), "M_Hazard", (xw, 0, FL))
            for y in (-1, 1):
                A.add(box(0.07, 1.25, 0.07, 0.008), "M_PaintWhite", (xw, y * 1.2, 2.14))
        else:
            A.add(box(0.12, 5.0, 0.5, 0.015, base=True), "M_PaintWhite", (xw, 0, 0))
            A.add(box(0.07, 3.6, 0.07, 0.008), "M_PaintWhite", (xw, 0, 2.14))
            A.add(box(0.07, 0.07, 2.4, 0.008, base=True), "M_PaintWhite", (xw, 0, ZC))
        for y in (-1.2, 1.2):
            h = math.sqrt(R * R - 1.2 * 1.2)
            A.add(box(0.07, 0.07, h, 0.008, base=True), "M_PaintWhite", (xw, y, ZC))
    end_wall(-4.93, False)
    end_wall(4.93, True)
    # door leaf, swung open outward (hinge at y=+0.5)
    D = Grp(A, (5.02, 0.50, FL), (0, 0, 12))
    D.add(box(0.98, 0.05, 1.98, 0.012, base=True), "M_PaintWhite", (0.49, 0, 0.0))
    D.add(box(0.56, 0.064, 0.8, 0.008), "M_DarkMetal", (0.49, 0, 1.42))
    D.add(box(0.48, 0.07, 0.72, 0.0), "M_Glass", (0.49, 0, 1.42))
    D.add(box(0.9, 0.06, 0.3, 0.006), "M_TreadPlate", (0.49, 0, 0.2))
    for sy in (-1, 1):
        D.add(pipe([(0.82, sy * 0.025, 0.95), (0.82, sy * 0.08, 0.95), (0.82, sy * 0.08, 1.2), (0.82, sy * 0.025, 1.2)], 0.012, 0.03, 6), "M_Steel")
    for z in (0.3, 1.7):
        D.add(cyl(0.025, 0.14, 8).tf(loc=(0, 0, -0.07)), "M_Steel", (0.0, 0, z), uvs=3)
    # threshold ramp
    A.add(prism([(0, 0), (0.55, 0), (0, FL)], 1.2, 0.0), "M_TreadPlate", (5.0, 0, 0))
    # ---- -X end: ventilation unit + duct
    V = Grp(A, (-5.3, 1.25, 0.0))
    V.add(box(0.6, 1.0, 1.0, 0.03, base=True), "M_PaintGrey", (0, 0, 0.75))
    V.add(ring(0.38, 0.32, 0.08, 20, bevel=0.01), "M_DarkMetal", (-0.3, 0, 1.25), (0, -90, 0))
    V.add(cyl(0.32, 0.01, 20), "M_DarkMetal", (-0.29, 0, 1.25), (0, -90, 0))
    V.add(cyl(0.08, 0.07, 10), "M_Steel", (-0.3, 0, 1.25), (0, -90, 0))
    for i in range(6):
        V.add(box(0.012, 0.3, 0.08), "M_Steel", (-0.345, 0.17 * math.cos(i * math.pi / 3), 1.25 + 0.17 * math.sin(i * math.pi / 3)), (i * 60, 0, 0))
    for sy in (-1, 1):
        V.add(box(0.08, 0.08, 0.75, 0.01, base=True), "M_DarkMetal", (-0.2, sy * 0.4, 0))
        V.add(box(0.08, 0.08, 0.75, 0.01, base=True), "M_DarkMetal", (0.2, sy * 0.4, 0))
    V.add(box(0.3, 0.8, 0.012), "M_Hazard", (0.0, 0, 1.756))
    V.add(pipe([(0.0, -0.5, 1.3), (0.0, -1.0, 1.3), (0.0, -1.25, 1.6), (0.3, -1.25, 1.6)], 0.11, 0.2, 10), "M_Foil")
    # ---- -X end exterior: water/nutrient tank on -Y side
    Tk = Grp(A, (-5.55, -1.3, 0))
    Tk.add(lathe([(0, 0.1), (0.42, 0.1), (0.5, 0.2), (0.5, 1.45), (0.38, 1.62), (0.12, 1.68), (0, 1.68)], 18, closed=False), "M_PaintWhite")
    for z in (0.5, 1.1):
        Tk.add(ring(0.515, 0.495, 0.05, 18), "M_DarkMetal", (0, 0, z))
    for i in range(3):
        a = math.radians(30 + i * 120)
        Tk.add(box(0.1, 0.1, 0.22, 0.012, base=True), "M_DarkMetal", (0.4 * math.cos(a), 0.4 * math.sin(a), 0))
    Tk.add(cyl(0.1, 0.08, 10, bevel=0.01), "M_PaintOrange", (0, 0, 1.68))
    Tk.add(pipe([(0.45, 0, 0.4), (0.62, 0, 0.4), (0.62, 0, 0.9)], 0.03, 0.08, 8), "M_Steel")
    # ---- interior planter racks, two rows, aisle 1.2 m+
    for side in (-1, 1):
        yc = side * 1.55
        for m in range(4):
            xc = -3.0 + m * 2.0 + (0.0 if m < 3 else -0.05)
            Rk = Grp(A, (xc, yc, FL))
            for ax in (-0.9, 0.9):
                for ay in (-0.4, 0.4):
                    Rk.add(box(0.05, 0.05, 1.66, 0.006, base=True), "M_DarkMetal", (ax, ay, 0))
                Rk.add(box(0.04, 0.8, 0.04, 0.0), "M_DarkMetal", (ax, 0, 0.25))
            for z in (0.50, 1.10):
                Rk.add(box(1.86, 0.86, 0.22, 0.025, base=True), "M_CratePlastic", (0, 0, z))
                Rk.add(box(1.76, 0.76, 0.03, base=True), "M_Regolith", (0, 0, z + 0.205), uvs=4)
                for ay in (-0.43, 0.43):
                    Rk.add(box(1.9, 0.03, 0.05, 0.006), "M_DarkMetal", (0, ay, z - 0.02))
                # irrigation drip line + stakes
                Rk.add(tube((-0.85, 0, z + 0.27), (0.85, 0, z + 0.27), 0.012, 6), "M_Rubber")
                for k in range(6):
                    Rk.add(cyl(0.008, 0.07, 5), "M_Steel", (-0.75 + k * 0.3, 0, z + 0.21), uvs=3)
            # grow lights: under upper tier and on top bar
            for z in (1.06, 1.63):
                Rk.add(box(1.7, 0.14, 0.04, 0.008), "M_DarkMetal", (0, 0, z + 0.02))
                Rk.add(box(1.6, 0.09, 0.012), "M_Lamp", (0, 0, z - 0.005))
            Rk.add(box(1.86, 0.04, 0.04), "M_DarkMetal", (0, -0.4, 1.64))
            Rk.add(box(1.86, 0.04, 0.04), "M_DarkMetal", (0, 0.4, 1.64))
        # supply pipe along the wall
        A.add(tube((-4.8, side * 2.1, 1.0), (4.0, side * 2.1, 1.0), 0.025, 8), "M_Steel")
        for m in range(4):
            A.add(pipe([(-3.0 + m * 2.0, side * 2.1, 1.0), (-3.0 + m * 2.0, side * 2.02, 1.0), (-3.0 + m * 2.0, side * 1.98, 1.36)], 0.012, 0.03, 6), "M_Rubber")
    # interior control pedestal near the door (-Y side of aisle, out of the way)
    A.add(box(0.25, 0.2, 1.0, 0.015, base=True), "M_PaintGrey", (4.5, -0.95, FL))
    A.add(box(0.3, 0.02, 0.22).fit_uv(), "M_Screen", (4.5, -0.84, FL + 1.12), (20, 0, 0))
    A.add(box(0.36, 0.06, 0.28, 0.01), "M_DarkMetal", (4.5, -0.87, FL + 1.11), (20, 0, 0))
    A.finish(views=[{"dir": (1.0, 0.85, 0.45)}, {"dir": (-1.0, -0.7, 0.5)},
                    {"pos": (6.8, 0.0, 1.6), "target": (0, 0, 1.2), "lens": 24}])


# ================================================================== SM_SolarArray
@asset("Places")
def SM_SolarArray(A):
    TILT = 35.0
    PW, PD = 2.7, 2.4
    cs, sn = math.cos(math.radians(TILT)), math.sin(math.radians(TILT))
    ZC = 1.72
    xs = (-4.35, -1.45, 1.45, 4.35)
    for row, yc in enumerate((-1.62, 1.62)):
        for xc in xs:
            P = Grp(A, (xc, yc, ZC), (TILT, 0, 0))
            # frame
            for sy in (-1, 1):
                P.add(box(PW, 0.07, 0.07, 0.01), "M_PaintWhite", (0, sy * (PD / 2 - 0.035), 0))
            for sx in (-1, 0, 1):
                P.add(box(0.07 if sx else 0.05, PD - 0.1, 0.07, 0.01), "M_PaintWhite", (sx * (PW / 2 - 0.035), 0, 0))
            for sx in (-1, 1):
                P.add(box(PW / 2 - 0.09, PD - 0.14, 0.02), "M_SolarCell", (sx * (PW / 4 - 0.005), 0, 0.02))
                P.add(box(PW / 2 - 0.09, PD - 0.14, 0.015), "M_PaintGrey", (sx * (PW / 4 - 0.005), 0, -0.005))
            for y in (-0.8, 0.0, 0.8):
                P.add(box(PW - 0.1, 0.06, 0.08, 0.008), "M_DarkMetal", (0, y, -0.07))
            P.add(box(0.3, 0.2, 0.08, 0.012), "M_PaintGrey", (0.35, 0.25, -0.07))
            # tracker actuator bracket
            P.add(box(0.12, 0.3, 0.14, 0.015), "M_PaintOrange", (0, 0, -0.14))
            # supports (world coords)
            for sx in (-1, 1):
                x = xc + sx * 1.0
                yf, zf = yc - 0.8 * cs, ZC - 0.8 * sn - 0.10
                yr, zr = yc + 0.8 * cs, ZC + 0.8 * sn - 0.10
                A.add(beam((x, yf, 0.04), (x, yf, zf), 0.07), "M_DarkMetal")
                A.add(beam((x, yr, 0.04), (x, yr, zr), 0.07), "M_DarkMetal")
                A.add(beam((x, yf, 0.12), (x, yr, zr - 0.15), 0.045), "M_DarkMetal")
                for (yy) in (yf, yr):
                    A.add(box(0.32, 0.32, 0.05, 0.012, base=True), "M_PaintGrey", (x, yy, 0))
                    for bx in (-0.11, 0.11):
                        A.add(cyl(0.018, 0.03, 6), "M_Steel", (x + bx, yy + bx, 0.05), uvs=3)
            yr, zr = yc + 0.8 * cs, ZC + 0.8 * sn - 0.10
            A.add(tube((xc - 1.0, yr, 0.25), (xc + 1.0, yr, zr - 0.2), 0.02, 6), "M_Steel")
            A.add(tube((xc + 1.0, yr, 0.25), (xc - 1.0, yr, zr - 0.2), 0.02, 6), "M_Steel")
            # drop cable to the trunk
            jx = xc + 0.35
            jy, jz = yc + 0.25 * cs + 0.1 * sn, ZC + 0.25 * sn - 0.1 * cs
            A.add(pipe([(jx, jy, jz), (jx, jy, jz - 0.25), (jx, yc + 0.8 * cs + 0.05, 0.5), (jx, yc + 0.8 * cs + 0.05, 0.05),
                        (jx, 0.12 if yc > 0 else -0.12, 0.05)] if yc < 0 else
                       [(jx, jy, jz), (jx, jy, jz - 0.25), (jx, yc - 0.3, 0.6), (jx, yc - 0.6, 0.05), (jx, 0.12, 0.05)],
                       0.022, 0.1, 6), "M_Rubber")
        # torque tube along the row
        A.add(cyl(0.06, 11.5, 10).tf(loc=(0, 0, -5.75)), "M_Steel", (0, yc - 0.0 + 0.16 * sn, ZC - 0.16 * cs), (0, 90, 0))
        # tracker motor at row centre
        A.add(box(0.3, 0.3, 0.3, 0.03), "M_PaintOrange", (0, yc + 0.16 * sn, ZC - 0.16 * cs))
        A.add(beam((0, yc + 0.16 * sn, 0.04), (0, yc + 0.16 * sn, ZC - 0.3), 0.1), "M_DarkMetal")
        A.add(box(0.4, 0.4, 0.05, 0.012, base=True), "M_PaintGrey", (0, yc + 0.16 * sn, 0))
    # cable trunk along X at y=0
    for i in range(9):
        x = -5.4 + i * 1.2
        A.add(box(1.14, 0.34, 0.14, 0.02, base=True), "M_PaintGrey", (x + 0.6, 0, 0.02))
        A.add(box(0.08, 0.42, 0.18, 0.015, base=True), "M_DarkMetal", (x, 0, 0))
        A.add(box(0.3, 0.345, 0.006, base=True), "M_Hazard", (x + 0.6, 0, 0.16))
    A.add(box(0.08, 0.42, 0.18, 0.015, base=True), "M_DarkMetal", (5.4, 0, 0))
    # junction box at +X end, between the rows
    J = Grp(A, (5.25, 0.0, 0.0))
    for sx in (-1, 1):
        for sy in (-1, 1):
            J.add(box(0.07, 0.07, 0.45, 0.008, base=True), "M_DarkMetal", (sx * 0.27, sy * 0.38, 0))
    J.add(box(0.7, 0.92, 0.05, 0.01, base=True), "M_DarkMetal", (0, 0, 0.0))
    J.add(box(0.66, 0.9, 1.0, 0.03, base=True), "M_PaintGrey", (0, 0, 0.42))
    J.add(prism([(-0.4, 0), (0.42, 0), (0.42, 0.03), (-0.4, 0.1)], 1.0, 0.01), "M_PaintOrange", (0, 0, 1.42))
    J.add(box(0.02, 0.8, 0.86, 0.01), "M_PaintWhite", (0.335, 0, 0.92))            # door on +X face
    J.add(box(0.03, 0.04, 0.2, 0.008), "M_Steel", (0.355, -0.3, 0.92), uvs=3)       # handle
    for z in (0.62, 1.22):
        J.add(cyl(0.02, 0.1, 6).tf(loc=(0, 0, -0.05)), "M_Steel", (0.345, 0.4, z), uvs=3)
    J.add(box(0.012, 0.3, 0.2).fit_uv(), "M_Screen", (0.35, 0.12, 1.12))
    J.add(box(0.02, 0.34, 0.24, 0.006), "M_DarkMetal", (0.342, 0.12, 1.12))
    J.add(box(0.012, 0.5, 0.1), "M_Hazard", (0.348, 0.0, 0.6))
    for i in range(5):
        J.add(box(0.4, 0.02, 0.04), "M_DarkMetal", (0, -0.455, 0.7 + i * 0.09), (-25, 0, 0))
    J.add(cyl(0.05, 0.1, 10, bevel=0.01), "M_Lamp", (0.2, 0.3, 1.5))
    J.add(cyl(0.012, 0.7, 6), "M_Steel", (-0.2, -0.3, 1.5))
    J.add(pipe([(-0.36, 0, 0.16), (-0.2, 0, 0.16), (-0.1, 0, 0.3), (-0.1, 0, 0.44)], 0.07, 0.06, 8), "M_Rubber")
    # output connector (for a cable to the hub) on +Y face
    J.add(cyl(0.07, 0.06, 12, bevel=0.01), "M_DarkMetal", (0.0, 0.45, 0.7), (-90, 0, 0))
    J.add(ring(0.055, 0.04, 0.03, 12), "M_Steel", (0.0, 0.51, 0.7), (-90, 0, 0))
    A.finish(views=[{"dir": (1.0, -0.9, 0.5)}, {"dir": (0.8, 1.0, 0.35)}])


# ================================================================== SM_Quarters
@asset("Places")
def SM_Quarters(A):
    HZ, HR = 2.3, 2.0       # hull axis height, radius
    X0, X1 = -4.4, 2.3      # hull ends
    FL = 1.0                # porch / airlock floor level
    L = X1 - X0
    prof = [(0, 0), (1.1, 0.06), (1.7, 0.25), (1.95, 0.5), (2.0, 0.75), (2.0, L - 0.75), (1.95, L - 0.5), (1.7, L - 0.25), (1.1, L - 0.06), (0, L)]
    A.add(lathe(prof, 36, closed=False, r_ref=2.0), "M_PaintWhite", (X0, 0, HZ), (0, 90, 0))
    # ring frames + end bands
    for x in (-3.6, -2.0, -0.4, 1.2):
        A.add(ring(2.07, 1.97, 0.14, 36, bevel=0.02).tf(loc=(0, 0, -0.07)), "M_PaintGrey", (x, 0, HZ), (0, 90, 0))
    A.add(ring(2.03, 1.97, 0.5, 36).tf(loc=(0, 0, -0.25)), "M_Foil", (-2.8, 0, HZ), (0, 90, 0))
    A.add(ring(2.025, 1.97, 0.3, 36).tf(loc=(0, 0, -0.15)), "M_PaintOrange", (1.75, 0, HZ), (0, 90, 0))
    # longitudinal stringers
    for ang in (35, 145, 215, 325):
        a = math.radians(ang)
        A.add(box(5.6, 0.08, 0.06, 0.01), "M_PaintGrey", (-1.2, 2.02 * math.cos(a), HZ + 2.02 * math.sin(a)), (ang - 90, 0, 0))
    # ---- cradles
    for x in (-3.2, -1.0, 1.3):
        A.add(lathe([(2.0, -0.16), (2.2, -0.16), (2.2, 0.16), (2.0, 0.16)], 16, 215, 325), "M_DarkMetal", (x, 0, HZ), X_ARC)
        for sy in (-1, 1):
            A.add(beam((x, sy * 1.85, 0.05), (x, sy * 1.5, 1.0), 0.22, 0.2), "M_PaintGrey")
            A.add(box(0.6, 0.6, 0.07, 0.015, base=True), "M_DarkMetal", (x, sy * 1.87, 0))
            A.add(beam((x, sy * 1.8, 0.2), (x, sy * 0.5, 0.36), 0.08), "M_DarkMetal")
        A.add(box(0.2, 3.6, 0.12, 0.015, base=True), "M_PaintGrey", (x, 0, 0.07))
        A.add(box(0.24, 0.4, 0.2, 0.015, base=True), "M_DarkMetal", (x, 0, 0.12))
    for sy in (-1, 1):
        A.add(tube((-3.2, sy * 1.85, 0.3), (-1.0, sy * 1.6, 0.9), 0.035), "M_DarkMetal")
        A.add(tube((1.3, sy * 1.85, 0.3), (-1.0, sy * 1.6, 0.9), 0.035), "M_DarkMetal")
    # ---- windows
    tl = math.degrees(math.asin(0.35 / HR))
    for (x, side) in ((-3.0, 1), (-1.2, 1), (0.5, 1), (-2.8, -1), (0.4, -1)):
        W = Grp(A, (x, side * HR * math.cos(math.radians(tl)) * 0.985, HZ + 0.35), (-side * (90 - tl), 0, 0))
        W.add(cyl(0.31, 0.05, 20), "M_DarkMetal", (0, 0, -0.01))
        W.add(ring(0.39, 0.29, 0.09, 20, bevel=0.02), "M_PaintGrey", (0, 0, 0.0))
        W.add(cyl(0.295, 0.02, 20), "M_Glass", (0, 0, 0.05))
        bolt_circle(W, 10, 0.345, 0.085, 0.014, 0.012)
        W.add(box(0.5, 0.05, 0.03, 0.006), "M_DarkMetal", (0, 0.44, 0.03))   # drip/shade lip
    # ---- airlock vestibule on +X
    AX = 3.2
    A.add(box(1.25, 1.75, 2.4, 0.16, base=True), "M_PaintWhite", (AX - 0.625, 0, FL - 0.2))
    A.add(ring(1.3, 1.1, 0.14, 24, bevel=0.02).tf(loc=(0, 0, -0.07)), "M_PaintGrey", (2.22, 0, HZ), (0, 90, 0))
    A.add(box(0.06, 1.2, 2.1, 0.012, base=True), "M_DarkMetal", (AX, 0, FL - 0.05))
    A.add(box(0.07, 0.94, 1.92, 0.02, base=True), "M_PaintGrey", (AX + 0.03, 0, FL + 0.02))
    A.add(cyl(0.2, 0.03, 16), "M_DarkMetal", (AX + 0.05, 0, FL + 1.5), (0, 90, 0))
    A.add(ring(0.25, 0.18, 0.05, 16, bevel=0.01), "M_Steel", (AX + 0.05, 0, FL + 1.5), (0, 90, 0))
    A.add(cyl(0.185, 0.015, 16), "M_Glass", (AX + 0.085, 0, FL + 1.5), (0, 90, 0))
    A.add(torus(0.16, 0.018, 16, 6), "M_PaintOrange", (AX + 0.16, 0, FL + 0.95), (0, 90, 0))   # hatch wheel
    for i in range(3):
        a = math.radians(i * 120 + 90)
        A.add(tube((AX + 0.16, 0, FL + 0.95), (AX + 0.16, 0.16 * math.cos(a), FL + 0.95 + 0.16 * math.sin(a)), 0.012, 6), "M_PaintOrange")
    A.add(cyl(0.035, 0.11, 8), "M_Steel", (AX + 0.06, 0, FL + 0.95), (0, 90, 0))
    for z in (0.3, 1.6):
        A.add(box(0.05, 0.08, 0.16, 0.01), "M_Steel", (AX + 0.045, -0.5, FL + z), uvs=3)
    A.add(box(0.03, 1.1, 0.1), "M_Hazard", (AX + 0.035, 0, FL + 2.02))
    for sy in (-1, 1):
        A.add(box(0.1, 0.16, 0.1, 0.015), "M_DarkMetal", (AX + 0.03, sy * 0.72, FL + 2.0))
        A.add(box(0.02, 0.12, 0.07), "M_Lamp", (AX + 0.085, sy * 0.72, FL + 2.0))
    A.add(box(0.12, 0.3, 0.4, 0.015), "M_PaintGrey", (AX + 0.04, 0.72, FL + 1.2))            # keypad box
    A.add(box(0.012, 0.2, 0.14).fit_uv(), "M_Screen", (AX + 0.105, 0.72, FL + 1.28))
    # ---- porch + steps (+X)
    PX0, PX1 = AX, 4.15
    A.add(box(PX1 - PX0, 1.6, 0.06, 0.008), "M_TreadPlate", ((PX0 + PX1) / 2, 0, FL - 0.03))
    for sy in (-1, 1):
        A.add(box(PX1 - PX0, 0.06, 0.14, 0.01), "M_PaintGrey", ((PX0 + PX1) / 2, sy * 0.8, FL - 0.07))
        A.add(beam((PX1 - 0.1, sy * 0.74, 0.04), (PX1 - 0.1, sy * 0.74, FL - 0.06), 0.09), "M_DarkMetal")
        A.add(box(0.3, 0.3, 0.05, 0.01, base=True), "M_DarkMetal", (PX1 - 0.1, sy * 0.74, 0))
        A.add(beam((PX1 - 0.1, sy * 0.74, 0.1), (PX0 - 0.3, sy * 0.74, FL - 0.25), 0.05), "M_DarkMetal")
    NS, RUN, RISE = 4, 0.30, 0.2
    for k in range(1, NS + 1):
        A.add(box(RUN + 0.02, 1.4, 0.05, 0.008), "M_TreadPlate", (PX1 + (k - 0.5) * RUN, 0, FL - k * RISE - 0.025))
    xe = PX1 + NS * RUN
    for sy in (-1, 1):
        A.add(beam((PX1 - 0.02, sy * 0.72, FL - 0.08), (xe + 0.08, sy * 0.72, 0.06), 0.05, 0.16), "M_PaintGrey")
        A.add(box(0.2, 0.14, 0.04, 0.008, base=True), "M_DarkMetal", (xe + 0.08, sy * 0.72, 0))
        # handrails: porch + stair
        pts = [(PX0 + 0.08, sy * 0.78, FL + 1.0), (PX1, sy * 0.78, FL + 1.0), (xe, sy * 0.78, FL - NS * RISE + 1.0)]
        A.add(sweep(fillet(pts, 0.08, 3), r=0.024, segs=8), "M_PaintOrange")
        pts2 = [(p[0], p[1], p[2] - 0.5) for p in pts]
        A.add(sweep(fillet(pts2, 0.08, 3), r=0.018, segs=8), "M_PaintOrange")
        for (x, zb) in ((PX0 + 0.08, FL), (PX1 - 0.03, FL), (PX1 + 2 * RUN, FL - 2 * RISE), (xe, FL - NS * RISE)):
            A.add(tube((x, sy * 0.78, zb - 0.05), (x, sy * 0.78, zb + 1.0), 0.02, 8), "M_PaintOrange")
    # ---- roof equipment
    A.add(box(2.2, 1.2, 0.1, 0.02), "M_DarkMetal", (-0.4, 0, HZ + HR + 0.02))
    for i in range(12):
        A.add(box(0.03, 1.1, 0.22, 0.0, base=True), "M_Steel", (-1.37 + i * 0.176, 0, HZ + HR + 0.06))
    A.add(box(2.24, 0.05, 0.3, 0.01, base=True), "M_PaintGrey", (-0.4, 0.58, HZ + HR + 0.03))
    A.add(box(2.24, 0.05, 0.3, 0.01, base=True), "M_PaintGrey", (-0.4, -0.58, HZ + HR + 0.03))
    # top hatch dome
    A.add(lathe([(0, 0.22), (0.3, 0.2), (0.45, 0.1), (0.5, 0.0), (0.5, -0.12), (0, -0.12)], 20, closed=False), "M_PaintGrey", (1.3, 0, HZ + HR - 0.02))
    A.add(ring(0.56, 0.48, 0.06, 20, bevel=0.01), "M_DarkMetal", (1.3, 0, HZ + HR - 0.05))
    A.add(pipe([(1.05, 0, HZ + HR + 0.17), (1.05, 0, HZ + HR + 0.28), (1.55, 0, HZ + HR + 0.28), (1.55, 0, HZ + HR + 0.17)], 0.016, 0.05, 6), "M_Steel")
    # pipe run along upper +Y shoulder
    a = math.radians(52)
    py, pz = 2.1 * math.cos(a), HZ + 2.1 * math.sin(a)
    A.add(pipe([(-3.9, py - 0.25, pz - 0.4), (-3.7, py, pz), (1.9, py, pz), (2.1, py - 0.3, pz - 0.5)], 0.05, 0.15, 8), "M_Steel")
    A.add(tube((-3.7, py + 0.08, pz - 0.12), (1.9, py + 0.08, pz - 0.12), 0.028, 6), "M_PaintOrange")
    for x in (-3.0, -1.4, 0.2, 1.6):
        A.add(box(0.08, 0.22, 0.2, 0.01), "M_DarkMetal", (x, py + 0.0, pz - 0.08), (52 - 90, 0, 0))
    # ---- antenna mast at the -X end
    AXm = -3.0
    A.add(box(0.4, 0.4, 0.12, 0.02), "M_DarkMetal", (AXm, 0, HZ + HR + 0.02))
    A.add(cyl(0.045, 1.7, 10), "M_Steel", (AXm, 0, HZ + HR + 0.05))
    for sx, sy in ((1, 0), (-0.5, 0.87), (-0.5, -0.87)):
        A.add(tube((AXm + sx * 0.55, sy * 0.55, HZ + HR - 0.1), (AXm, 0, HZ + HR + 1.1), 0.012, 6), "M_DarkMetal")
    Dg = Grp(A, (AXm, 0, HZ + HR + 1.45), (0, 55, 25))
    Dg.add(lathe([(0, 0), (0.25, 0.03), (0.45, 0.10), (0.56, 0.17), (0.575, 0.17), (0.46, 0.085), (0.25, 0.0), (0, -0.04)], 20, closed=False), "M_PaintWhite", (0, 0, 0.12))
    Dg.add(cyl(0.06, 0.14, 10), "M_DarkMetal", (0, 0, 0.0))
    for i in range(3):
        an = math.radians(i * 120)
        Dg.add(tube((0.4 * math.cos(an), 0.4 * math.sin(an), 0.21), (0, 0, 0.55), 0.01, 5), "M_Steel")
    Dg.add(cyl(0.04, 0.09, 8, bevel=0.008), "M_PaintOrange", (0, 0, 0.52))
    A.add(cyl(0.012, 1.1, 6, r2=0.006), "M_Steel", (AXm, 0, HZ + HR + 1.75))
    A.add(cyl(0.04, 0.06, 8), "M_Lamp", (AXm, 0, HZ + HR + 1.72), uvs=1)
    # ---- foil-wrapped tank + life-support box on the +Y side
    Tk = Grp(A, (-2.1, 2.0, 0))
    Tk.add(lathe([(0, 0), (0.28, 0.03), (0.4, 0.14), (0.4, 1.5), (0.28, 1.61), (0, 1.64)], 18, closed=False).tf(loc=(0, 0, -0.82)), "M_Foil", (0, 0, 0.6), (0, 90, 0))
    for x in (-0.5, 0.5):
        Tk.add(box(0.12, 0.8, 0.25, 0.015, base=True), "M_DarkMetal", (x, 0, 0))
        Tk.add(ring(0.42, 0.395, 0.06, 18).tf(loc=(0, 0, -0.03)), "M_Steel", (x, 0, 0.6), (0, 90, 0))
    A.add(pipe([(-1.7, 2.0, 1.0), (-1.7, 2.0, 1.25), (-1.7, 1.8, 1.5)], 0.035, 0.1, 8), "M_Steel")
    LS = Grp(A, (0.2, 2.05, 0))
    LS.add(box(1.3, 0.7, 0.9, 0.03, base=True), "M_PaintGrey", (0, 0, 0.12))
    LS.add(box(1.36, 0.76, 0.12, 0.015, base=True), "M_DarkMetal")
    for i in range(6):
        LS.add(box(0.9, 0.03, 0.05), "M_DarkMetal", (-0.1, 0.355, 0.35 + i * 0.09), (25, 0, 0))
    LS.add(ring(0.24, 0.19, 0.06, 16, bevel=0.01), "M_DarkMetal", (0.2, 0, 1.02))
    LS.add(cyl(0.19, 0.02, 16), "M_DarkMetal", (0.2, 0, 1.02))
    LS.add(box(0.012, 0.4, 0.14), "M_Hazard", (0.656, 0, 0.8))
    A.add(pipe([(0.2 - 0.4, 2.05, 1.0), (-0.2, 2.05, 1.3), (-0.2, 1.75, 1.55)], 0.08, 0.12, 8), "M_Foil")
    # ---- regolith bags berm on the -Y side
    rng = random.Random(42)
    lines = [(0.12, -2.42), (0.12, -2.0), (0.12, -1.58), (0.34, -2.2), (0.34, -1.78), (0.56, -2.0), (0.56, -1.62), (0.78, -1.82), (1.0, -1.72)]
    for li, (z, y) in enumerate(lines):
        n = 7
        off = 0.37 if (li % 2) else 0.0
        for i in range(n):
            if z > 0.7 and (i == 0 or i == n - 1):
                continue
            x = -3.45 + i * 0.74 + off + rng.uniform(-0.04, 0.04)
            g = ico(1.0, 2).tf(scale=(0.40, 0.24, 0.125))
            s1, s2 = rng.uniform(0, 6), rng.uniform(0, 6)
            g.deform(lambda c: (c.x, c.y + 0.015 * math.sin(c.x * 9 + s1), max(c.z, -0.105) + 0.012 * math.sin(c.x * 7 + s2) * math.cos(c.y * 9)))
            A.add(g, "M_Fabric", (x, y + rng.uniform(-0.03, 0.03), z), (rng.uniform(-4, 4), rng.uniform(-4, 4), rng.uniform(-9, 9)), uvs=1.5)
    A.finish(views=[{"dir": (1.0, 0.85, 0.4)}, {"dir": (0.6, -1.0, 0.35)}, {"pos": (7.5, 1.8, 2.2), "target": (3.2, 0, 1.6), "lens": 30}])


if __name__ == "__main__":
    run(cli_names())
