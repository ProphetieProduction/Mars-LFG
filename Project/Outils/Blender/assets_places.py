"""MegaJam2026 places (natural + wreck bits): SM_Rock_A/B/C,
SM_HullPanel, SM_DebrisRamp, SM_Debris_A, SM_Debris_B.
The ground itself is a Landscape: Project/Outils/Terrain/make_heightmap.py and make_landscape.py."""
import math, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mjlib import *


# ------------------------------------------------------------------ rocks
def rock_geo(seed, size, sub=4, cuts=16, lump=0.13):
    g = ico(1.0, sub)
    rng = np.random.default_rng(seed)
    v = np.array([list(p.co) for p in g.bm.verts])
    for _ in range(cuts):
        nrm = rng.normal(size=3); nrm /= np.linalg.norm(nrm)
        d = rng.uniform(0.48, 0.8)
        t = np.clip(v @ nrm - d, 0, None)
        v -= np.outer(t, nrm) * 0.95

    def n3(p, f, s):
        r2 = np.random.default_rng(s)
        D = r2.normal(size=(7, 3)) * f; ph = r2.random(7) * 6.28
        return np.sin(p @ D.T + ph).sum(1) / 7.0

    l1 = n3(v, 1.6, seed + 1)
    v *= (1 + lump * l1 + 0.07 * n3(v, 4.5, seed + 2) + 0.025 * n3(v, 11.0, seed + 3))[:, None]
    tilt = rng.normal(size=3) * 0.25 + np.array([0, 0, 1.0])
    st = np.tanh(3.0 * np.sin((v @ tilt) * 9.0 + l1 * 3.0))
    v *= (1 + 0.045 * st)[:, None]
    v *= np.array(size) / 2.0
    zmin = v[:, 2].min(); hgt = v[:, 2].max() - zmin
    v[:, 2] = np.maximum(v[:, 2], zmin + 0.14 * hgt)
    v[:, 2] -= v[:, 2].min()
    for p, c in zip(g.bm.verts, v):
        p.co = c
    g.bm.normal_update()
    return g


def rock_asset(A, seed, size, sub, chunks):
    A.add(rock_geo(seed, size, sub), "M_Rock")
    rng = np.random.default_rng(seed + 100)
    for i in range(chunks):
        a = rng.uniform(0, 2 * np.pi)
        s = rng.uniform(0.16, 0.3) * size[0]
        d = 0.5 * size[0] * rng.uniform(0.85, 1.05)
        g = rock_geo(seed + 10 + i, (s, s * rng.uniform(0.7, 1.2), s * rng.uniform(0.5, 0.8)), 2, 7, 0.2)
        A.add(g, "M_Rock", (d * math.cos(a), d * 0.8 * math.sin(a), -0.02), (0, 0, rng.uniform(0, 360)))
    A.finish(sharp=32, views=[{'dir': (1, 0.85, 0.3)}])


@asset("Places")
def SM_Rock_A(A):
    rock_asset(A, 301, (1.15, 0.95, 0.95), 4, 2)


@asset("Places")
def SM_Rock_B(A):
    rock_asset(A, 317, (1.6, 1.3, 1.35), 4, 3)


@asset("Places")
def SM_Rock_C(A):
    rock_asset(A, 332, (3.1, 2.6, 2.7), 5, 4)


# ------------------------------------------------------------------ wreck helpers
def torn_plate(lx, ly, R, thick, nx, ny, seed, jag=0.12, warp=None):
    """Curved (radius R about X axis, arching in Y) plate with ragged edges.
    Returns (outer Geo, inner+rim Geo, pos(u, v, off) function). Apex top at z=0 before warp."""
    rng = np.random.default_rng(seed)
    U = np.zeros((ny + 1, nx + 1)); V = np.zeros((ny + 1, nx + 1))
    for j in range(ny + 1):
        for i in range(nx + 1):
            u = -lx / 2 + lx * i / nx; v = -ly / 2 + ly * j / ny
            if i == 0: u += rng.uniform(0, jag)
            if i == nx: u -= rng.uniform(0, jag)
            if j == 0: v += rng.uniform(0, jag)
            if j == ny: v -= rng.uniform(0, jag)
            U[j, i] = u; V[j, i] = v

    def pos(u, v, off=0.0):
        a = v / R
        p = Vector((u, (R + off) * math.sin(a), (R + off) * math.cos(a) - R))
        return Vector(warp(p)) if warp else p

    outer = Geo(); inner = Geo()
    uo = outer.uvl(); ui = inner.uvl()
    T = [[outer.bm.verts.new(pos(U[j, i], V[j, i], 0)) for i in range(nx + 1)] for j in range(ny + 1)]
    Bt = [[inner.bm.verts.new(pos(U[j, i], V[j, i], -thick)) for i in range(nx + 1)] for j in range(ny + 1)]
    T2 = [[None] * (nx + 1) for _ in range(ny + 1)]
    for j in range(ny):
        for i in range(nx):
            q = [(j, i), (j, i + 1), (j + 1, i + 1), (j + 1, i)]
            f = outer.bm.faces.new([T[a][b] for a, b in q])
            for l, (a, b) in zip(f.loops, q):
                l[uo].uv = (U[a, b], V[a, b])
            f = inner.bm.faces.new([Bt[a][b] for a, b in reversed(q)])
            for l, (a, b) in zip(f.loops, list(reversed(q))):
                l[ui].uv = (U[a, b], V[a, b])
    bnd = [(0, i) for i in range(nx)] + [(j, nx) for j in range(ny)] + [(ny, i) for i in range(nx, 0, -1)] + [(j, 0) for j in range(ny, 0, -1)]
    for k in range(len(bnd)):
        a = bnd[k]; b = bnd[(k + 1) % len(bnd)]
        for q in (a, b):
            if T2[q[0]][q[1]] is None:
                T2[q[0]][q[1]] = inner.bm.verts.new(pos(U[q[0], q[1]], V[q[0], q[1]], 0))
        f = inner.bm.faces.new([T2[a[0]][a[1]], Bt[a[0]][a[1]], Bt[b[0]][b[1]], T2[b[0]][b[1]]])
        for l, q in zip(f.loops, [(0, 0), (0, thick), (0.1, thick), (0.1, 0)]):
            l[ui].uv = q
    outer.uv = True; inner.uv = True
    return outer, inner, pos


def strut(a, b, r=0.035, segs=6):
    return sweep([a, b], r=r, segs=segs)


def box_truss(A, p0, p1, w, h, bays, r=0.04, mat="M_Steel", up=(0, 0, 1)):
    """Lattice box truss from p0 to p1 (centre line), section w x h."""
    p0 = Vector(p0); p1 = Vector(p1)
    t = (p1 - p0).normalized()
    side = t.cross(Vector(up)).normalized()
    nrm = side.cross(t).normalized()
    corners = [(-1, -1), (1, -1), (1, 1), (-1, 1)]

    def pt(k, c):
        return p0 + (p1 - p0) * (k / bays) + side * (c[0] * w / 2) + nrm * (c[1] * h / 2)

    for c in corners:
        A.add(strut(pt(0, c), pt(bays, c), r), mat)
    for k in range(bays + 1):
        for ci in range(4):
            A.add(strut(pt(k, corners[ci]), pt(k, corners[(ci + 1) % 4]), r * 0.7), mat)
        if k < bays:
            for ci in range(4):
                c0 = corners[ci]; c1 = corners[(ci + 1) % 4]
                if (k + ci) % 2:
                    c0, c1 = c1, c0
                A.add(strut(pt(k, c0), pt(k + 1, c1), r * 0.6), mat)
    return pt


@asset("Places")
def SM_HullPanel(A):
    def warp(p):
        # curl one corner up, slight twist
        c = max(0.0, p.x - 0.5) * max(0.0, p.y - 0.1)
        return (p.x, p.y, p.z + c * c * 2.2 + 0.03 * p.x * p.y)
    o, i, pos = torn_plate(2.25, 1.65, 2.5, 0.05, 16, 12, 5, jag=0.14, warp=warp)
    zoff = 0.165
    A.add(o, "M_PaintWhite", (0, 0, zoff))
    A.add(i, "M_DarkMetal", (0, 0, zoff))
    # ribs/stringers on the underside
    for u in (-0.75, 0.0, 0.7):
        pts = [pos(u, v, -0.085) + Vector((0, 0, zoff)) for v in np.linspace(-0.68, 0.68, 9)]
        A.add(sweep(pts, profile=rect_profile(0.07, 0.07), up=(1, 0, 0)), "M_Steel")
    for v in (-0.45, 0.4):
        pts = [pos(u, v, -0.07) + Vector((0, 0, zoff)) for u in np.linspace(-0.98, 0.95, 9)]
        A.add(sweep(pts, profile=rect_profile(0.04, 0.05), up=(0, 1, 0)), "M_Steel")
    # raised access plate + bolts on top, scorch patch, torn foil flap
    for (u, v, su, sv, m) in ((-0.45, 0.2, 0.5, 0.4, "M_PaintGrey"), (0.35, -0.35, 0.35, 0.25, "M_Scorched")):
        pts_g = Geo()
        nn = 5
        vs = [[pts_g.bm.verts.new(pos(u + su * (a / nn - 0.5), v + sv * (b / nn - 0.5), 0.012) + Vector((0, 0, zoff))) for a in range(nn + 1)] for b in range(nn + 1)]
        for b in range(nn):
            for a in range(nn):
                pts_g.bm.faces.new([vs[b][a], vs[b][a + 1], vs[b + 1][a + 1], vs[b + 1][a]])
        ext = bmesh.ops.extrude_face_region(pts_g.bm, geom=pts_g.bm.faces[:])
        bmesh.ops.translate(pts_g.bm, vec=(0, 0, -0.02), verts=[e for e in ext["geom"] if isinstance(e, bmesh.types.BMVert)])
        pts_g.recalc()
        A.add(pts_g, m)
    for k in range(6):
        a = k / 6 * 2 * math.pi
        A.add(cyl(0.018, 0.02, 6), "M_Steel", pos(-0.45 + 0.2 * math.cos(a), 0.2 + 0.15 * math.sin(a), 0.01) + Vector((0, 0, zoff)))
    fo, fi, _ = torn_plate(0.7, 0.5, 0.6, 0.012, 6, 5, 9, jag=0.08)
    A.add(fo.join(fi), "M_Foil", (-1.0, -0.55, 0.06), (0, 12, 25))
    A.finish()


@asset("Places")
def SM_DebrisRamp(A):
    # walkable: slope from (x=-2.7, z=0) up to landing z=1.8 for x in [1.5, 3.0]; width 1.7 (y -0.85..0.85)
    x0, x1, x2 = -2.7, 1.5, 3.0
    H = 1.8
    W = 1.7
    L = math.hypot(x1 - x0, H)
    ang = math.degrees(math.atan2(H, x1 - x0))
    t = 0.06
    # continuous deck (single solid slab: slope + landing) - tread plate
    deck = prism([(x0 - 0.25, -0.10), (x0, -0.0), (x1, H), (x2, H), (x2, H - t), (x1 + 0.02, H - t), (x0 + 0.1, -0.10)], W)
    A.add(deck, "M_TreadPlate")
    # hull plates lying on the deck (thin, <2.5 cm lips)
    for k, (cx, w, l, yoff, m) in enumerate(((-1.75, 1.5, 1.55, 0.05, "M_PaintWhite"), (-0.15, 1.62, 1.5, -0.03, "M_PaintGrey"),
                                             (2.25, 1.3, 1.6, 0.0, "M_PaintWhite"))):
        if k < 2:
            zc = (cx - x0) / (x1 - x0) * H
            A.add(box(l, w, 0.022, 0.006), m, (cx, yoff, zc + 0.011 / math.cos(math.radians(ang))), (0, -ang, 0))
        else:
            A.add(box(l - 0.2, w + 0.3, 0.022, 0.006), m, (cx, yoff, H + 0.011))
    # anti-slip cleats across the slope (very low)
    for k in range(9):
        cx = x0 + 0.4 + k * 0.45
        zc = (cx - x0) / (x1 - x0) * H
        A.add(box(0.05, W - 0.1, 0.02, 0.005), "M_Hazard" if k % 3 == 0 else "M_Steel", (cx, 0, zc + 0.03), (0, -ang, 0))
    # fallen lattice truss carrying the slope
    d = 0.42
    off = Vector((math.sin(math.radians(ang)), 0, -math.cos(math.radians(ang)))) * (d / 2 + t + 0.03)
    box_truss(A, Vector((x0 + 0.6, 0, 0.26)) + off, Vector((x1 + 0.3, 0, H)) + off, 1.95, d, 6, 0.045, "M_Steel", up=(-math.sin(math.radians(ang)), 0, math.cos(math.radians(ang))))
    # landing support: wrecked equipment frame (4 legs splayed, braces) + crushed tank
    legs = [(1.6, -0.75), (1.6, 0.75), (2.95, -0.75), (2.95, 0.75)]
    for (lx, ly) in legs:
        sx = 0.18 * (1 if lx > 2 else -0.3); sy = 0.15 * (1 if ly > 0 else -1)
        A.add(sweep([(lx + sx, ly + sy, -0.05), (lx, ly, H - t)], profile=rect_profile(0.12, 0.12)), "M_DarkMetal")
        A.add(box(0.3, 0.3, 0.03, 0.008, base=True), "M_DarkMetal", (lx + sx, ly + sy, 0))
    for z in (0.55, 1.25):
        for (a, b) in ((0, 1), (2, 3), (0, 2), (1, 3)):
            pa = Vector((legs[a][0], legs[a][1], z)); pb = Vector((legs[b][0], legs[b][1], z))
            A.add(sweep([pa, pb], profile=rect_profile(0.07, 0.07)), "M_DarkMetal")
    for (a, b, z0, z1) in ((0, 2, 0.1, 1.7), (3, 1, 0.1, 1.7), (2, 3, 0.55, 1.7), (1, 0, 0.55, 1.25)):
        A.add(strut((legs[a][0], legs[a][1], z0), (legs[b][0], legs[b][1], z1), 0.03), "M_Steel")
    tank = lathe([(0, 0), (0.3, 0.02), (0.45, 0.15), (0.45, 1.0), (0.3, 1.14), (0, 1.16)], 16, closed=False)
    tank.deform(lambda p: (p.x * (1 - 0.25 * math.exp(-((p.z - 0.6) / 0.2) ** 2) * (p.x > 0)), p.y, p.z))
    A.add(tank, "M_PaintOrange", (2.3, 0.0, 0.5), (90, 0, 12))
    for zz in (0.25, 0.9):
        A.add(ring(0.47, 0.44, 0.06, 16).tf(loc=(0, 0, zz)), "M_DarkMetal", (2.3, 0.0, 0.5), (90, 0, 12))
    # side debris: leaning torn hull plate on -Y side, loose struts, cable
    o, i, pos = torn_plate(2.0, 1.3, 2.5, 0.04, 10, 8, 14, jag=0.15)
    A.add(o, "M_PaintWhite", (0.6, -1.12, 0.62), (68, 0, 8))
    A.add(i, "M_DarkMetal", (0.6, -1.12, 0.62), (68, 0, 8))
    A.add(pipe([(-1.9, 1.0, 0.04), (-0.6, 1.15, 0.05), (0.2, 1.05, 0.5), (1.3, 1.0, 0.9)], 0.04, 0.3, 6), "M_Steel")
    A.add(pipe([(1.4, 0.98, 0.0), (1.45, 1.0, 1.0), (1.9, 1.05, 1.76)], 0.035, 0.2, 6), "M_Steel")
    A.add(sweep(fillet([(-2.2, -1.0, 0.03), (-1.2, -1.15, 0.03), (-0.3, -0.95, 0.03), (0.1, -1.3, 0.03), (1.1, -1.45, 0.03)], 0.3, 4), r=0.025, segs=6), "M_Rubber")
    A.add(box(0.5, 0.35, 0.3, 0.03, base=True), "M_CratePlastic", (-0.9, 1.25, -0.03), (8, -5, 20))
    A.finish(views=[{"dir": (-0.6, -1, 0.5)}, {"dir": (1, 0.8, 0.5)}, {"dir": (0, -1, 0.05)}])


@asset("Places")
def SM_Debris_A(A):
    # bent strut cluster ~1.5 m
    rng = np.random.default_rng(77)
    hub = (0.0, 0.0, 0.32)
    A.add(ico(0.11, 2), "M_DarkMetal", hub)
    A.add(ring(0.14, 0.09, 0.05, 12, 0.008), "M_Steel", (0, 0, 0.295), (20, 15, 0))
    ends = [(0.75, 0.15, 0.03), (-0.7, 0.3, 0.05), (-0.25, -0.7, 0.04), (0.45, -0.5, 0.75), (-0.1, 0.55, 0.62), (0.6, 0.55, 0.05)]
    for k, e in enumerate(ends):
        e = Vector(e); h = Vector(hub)
        mid = (h + e) / 2 + Vector(rng.normal(size=3) * 0.12)
        r = 0.035 if k % 2 else 0.028
        A.add(pipe([h, mid, e], r, 0.25, 7, 5), "M_Steel" if k % 3 else "M_PaintOrange")
        A.add(ring(r + 0.014, r - 0.004, 0.05, 8, 0.004).tf(rot=(0, 0, 0)), "M_DarkMetal", h + (mid - h) * 0.35, ((mid - h).to_track_quat("Z", "Y").to_euler().x * 57.2958, (mid - h).to_track_quat("Z", "Y").to_euler().y * 57.2958, (mid - h).to_track_quat("Z", "Y").to_euler().z * 57.2958))
    # torn gusset plates + sheared end fitting
    A.add(plate([(0, 0), (0.42, 0.02), (0.36, 0.2), (0.2, 0.26), (0.05, 0.34), (-0.04, 0.15)], 0.015, 0.004), "M_PaintWhite", (0.1, 0.05, 0.18), (65, 10, 30))
    A.add(plate([(0, 0), (0.3, -0.04), (0.33, 0.16), (0.12, 0.22)], 0.012, 0.003), "M_DarkMetal", (-0.45, 0.1, 0.02), (4, -6, 140))
    A.add(box(0.14, 0.1, 0.08, 0.015), "M_DarkMetal", (0.75, 0.15, 0.045), (0, 8, 12))
    A.add(cyl(0.02, 0.14, 8), "M_Steel", (0.78, 0.15, 0.05), (90, 0, 12))
    A.add(sweep(fillet([(0.0, 0.0, 0.33), (0.2, -0.25, 0.2), (0.1, -0.5, 0.03), (0.4, -0.72, 0.02), (0.7, -0.6, 0.02)], 0.15, 4), r=0.014, segs=6), "M_Rubber")
    A.finish()


@asset("Places")
def SM_Debris_B(A):
    # torn panel + cable bundle ~1 m
    def warp(p):
        return (p.x, p.y, p.z + 0.5 * max(0.0, p.x - 0.1) ** 2 + 0.08 * math.sin(p.y * 5))
    o, i, pos = torn_plate(1.05, 0.8, 1.6, 0.03, 10, 8, 23, jag=0.12, warp=warp)
    z = 0.1
    A.add(o, "M_PaintWhite", (0, 0, z))
    A.add(i, "M_Foil", (0, 0, z))
    for u in (-0.3, 0.2):
        pts = [pos(u, v, -0.05) + Vector((0, 0, z)) for v in np.linspace(-0.32, 0.32, 6)]
        A.add(sweep(pts, profile=rect_profile(0.04, 0.045), up=(1, 0, 0)), "M_Steel")
    # junction box on top with a cable bundle spilling to the ground
    jb = pos(-0.2, 0.05, 0.0) + Vector((0, 0, z))
    A.add(box(0.22, 0.16, 0.09, 0.012, base=True), "M_DarkMetal", jb)
    A.add(box(0.12, 0.09, 0.012, 0.003, base=True), "M_Hazard", jb + Vector((0, 0, 0.09)))
    rng = np.random.default_rng(5)
    for k in range(5):
        y0 = -0.05 + k * 0.025
        e = Vector((-0.75 - rng.uniform(0, 0.25), -0.25 + k * 0.16 + rng.uniform(-0.05, 0.05), 0.014))
        path = [jb + Vector((-0.11, y0 - 0.0, 0.045)), jb + Vector((-0.22, y0, 0.05)), Vector((-0.5, y0 * 2 + rng.uniform(-0.1, 0.1), 0.03)), e]
        A.add(sweep(fillet(path, 0.1, 4), r=0.012 if k % 2 else 0.016, segs=6), "M_Rubber" if k != 2 else "M_PaintOrange")
        A.add(cyl(0.02, 0.05, 8, bevel=0.003), "M_Steel", e, (0, 90, rng.uniform(150, 210)))
    A.add(sweep([jb + Vector((-0.2, -0.09, 0.03)), jb + Vector((-0.2, 0.09, 0.03))], profile=rect_profile(0.03, 0.07)), "M_Strap")
    for (u, v) in ((0.3, 0.2), (0.35, -0.2), (-0.05, -0.28)):
        A.add(cyl(0.022, 0.02, 6), "M_Steel", pos(u, v, 0.0) + Vector((0, 0, z)))
    A.finish()


if __name__ == "__main__":
    run(cli_names())
