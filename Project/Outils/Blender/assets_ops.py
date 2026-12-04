"""MegaJam2026 site operations: SM_Robot, SM_RobotArm, SM_IceCrate, SM_Refinery,
SM_TunnelMachine, SM_TunnelCutter, SM_TunnelCrates, SM_CargoShip,
SM_HelmetLamp, SM_PortableKit, SM_PortablePanel, SM_ChargeStation.
Units = metres, +X forward, +Z up, origin on the ground at the centre of the footprint
unless the asset says otherwise."""
import math, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mjlib import *


# ------------------------------------------------------------------ helpers
def boxat(x0, x1, y0, y1, z0, z1, bevel=0.0):
    return box(x1 - x0, y1 - y0, z1 - z0, bevel).tf(loc=((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2))


def cylx(r, h, segs=16, bevel=0.0):
    """Cylinder along X, centred."""
    return cyl(r, h, segs, bevel=bevel, base=False).tf(rot=(0, 90, 0))


def cyly(r, h, segs=16, bevel=0.0):
    """Cylinder along Y, centred."""
    return cyl(r, h, segs, bevel=bevel, base=False).tf(rot=(90, 0, 0))


def rod(a, b, r=0.02, segs=6):
    return sweep([a, b], r=r, segs=segs)


def beam(a, b, w=0.06, h=None, up=(0, 0, 1)):
    return sweep([a, b], profile=rect_profile(w, h or w), up=up)


def zdir(d):
    """Euler degrees turning +Z onto direction d."""
    e = Vector(d).to_track_quat("Z", "Y").to_euler()
    return (math.degrees(e.x), math.degrees(e.y), math.degrees(e.z))


def bolts(A, c, R, n, axis="z", r=0.02, h=0.03, mat="M_Steel", a0=0.0):
    """Ring of n bolt heads of radius R around centre c, in the plane normal to axis."""
    for k in range(n):
        a = math.radians(a0) + 2 * math.pi * k / n
        ca, sa = R * math.cos(a), R * math.sin(a)
        if axis == "x":
            A.add(cyl(r, h, 6, base=False), mat, (c[0], c[1] + ca, c[2] + sa), (0, 90, 0))
        elif axis == "y":
            A.add(cyl(r, h, 6, base=False), mat, (c[0] + ca, c[1], c[2] + sa), (90, 0, 0))
        else:
            A.add(cyl(r, h, 6, base=False), mat, (c[0] + ca, c[1] + sa, c[2]))


def capsule(r, L, dome=None, segs=24, nd=5):
    """Tank with elliptical ends along Z, base at z=0, total length L."""
    dome = r * 0.5 if dome is None else dome
    p = [(0, 0)]
    for i in range(1, nd + 1):
        a = math.pi / 2 * i / nd
        p.append((r * math.sin(a), dome * (1 - math.cos(a))))
    for i in range(nd, 0, -1):
        a = math.pi / 2 * i / nd
        p.append((r * math.sin(a), L - dome * (1 - math.cos(a))))
    p.append((0, L))
    return lathe(p, segs, closed=False)


def handle_u(w, h, r=0.012):
    """U handle in the XZ plane, feet at z=0, grip along X."""
    return pipe([(-w / 2, 0, 0), (-w / 2, 0, h), (w / 2, 0, h), (w / 2, 0, 0)], r=r, radius=h * 0.6, segs=8)


def band(pts, w=0.05, t=0.006, axis=(1, 0, 0), rad=0.03, closed=False):
    """Flat strap along pts; w is measured along `axis` (normal of the plane the strap runs in)."""
    return sweep(fillet(pts, rad, 3), profile=rect_profile(t, w), up=axis, closed=closed)


def seg_box(a, b, wy, h, bevel=0.0, y=0.0):
    """Box from a=(x,z) to b=(x,z) in the XZ plane, width wy along Y, thickness h."""
    dx, dz = b[0] - a[0], b[1] - a[1]
    L = math.hypot(dx, dz)
    g = box(L, wy, h, bevel)
    return g.tf(loc=((a[0] + b[0]) / 2, y, (a[1] + b[1]) / 2), rot=(0, -math.degrees(math.atan2(dz, dx)), 0))


def ladder(A, p0, p1, side=(0, 1, 0), w=0.42, step=0.3, r=0.022, mat="M_Steel"):
    p0 = Vector(p0); p1 = Vector(p1); s = Vector(side).normalized() * (w / 2)
    for sg in (-1, 1):
        A.add(rod(p0 + s * sg, p1 + s * sg, r), mat)
    L = (p1 - p0).length
    n = max(2, int(L / step))
    for k in range(1, n):
        c = p0 + (p1 - p0) * (k / n)
        A.add(rod(c - s, c + s, r * 0.75, 5), mat)


def handrail(A, pts, h=1.0, r=0.022, mat="M_Steel", mid=True, post_every=1.2):
    """Posts + top rail (+ mid rail) along a polyline of deck points."""
    pts = [Vector(p) for p in pts]
    up = Vector((0, 0, h))
    A.add(sweep([p + up for p in pts], r=r, segs=6), mat)
    if mid:
        A.add(sweep([p + up * 0.5 for p in pts], r=r * 0.8, segs=5), mat)
    for i in range(len(pts)):
        A.add(rod(pts[i], pts[i] + up, r, 6), mat)
        if i + 1 < len(pts):
            d = (pts[i + 1] - pts[i]).length
            n = int(d / post_every)
            for k in range(1, n + 1):
                if k / (n + 1) < 1:
                    c = pts[i] + (pts[i + 1] - pts[i]) * (k / (n + 1))
                    A.add(rod(c, c + up, r, 6), mat)


def vents(A, x0, x1, y, z0, n, pitch=0.05, sy=1, mat="M_DarkMetal"):
    """Row of horizontal louvre slats on a face normal to Y (sy = outward sign)."""
    for i in range(n):
        A.add(boxat(x0, x1, y - 0.006, y + 0.006, z0 + i * pitch, z0 + i * pitch + pitch * 0.55), mat, (0, sy * 0.006, 0))


def ventsx(A, x, y0, y1, z0, n, pitch=0.05, sx=1, mat="M_DarkMetal"):
    """Row of horizontal louvre slats on a face normal to X."""
    for i in range(n):
        A.add(boxat(x - 0.006, x + 0.006, y0, y1, z0 + i * pitch, z0 + i * pitch + pitch * 0.55), mat, (sx * 0.006, 0, 0))


def handwheel(A, c, R=0.07, axis="x", mat="M_PaintOrange"):
    rot = {"x": (0, 90, 0), "y": (90, 0, 0), "z": (0, 0, 0)}[axis]
    A.add(torus(R, R * 0.16, 12, 5), mat, c, rot)
    for a in (0, 90):
        g = box(2 * R, R * 0.2, R * 0.2).tf(rot=(0, 0, a))
        A.add(g, mat, c, rot)
    A.add(cyl(R * 0.25, R * 0.9, 8, base=False), "M_Steel", c, rot)


def lamp_post_head(A, c, r=0.06, h=0.1):
    """Small beacon: dark base, lit dome, steel cage ring."""
    A.add(cyl(r * 1.25, h * 0.3, 12, bevel=0.005), "M_DarkMetal", c)
    A.add(cyl(r, h, 12, r2=r * 0.7), "M_Lamp", (c[0], c[1], c[2] + h * 0.3))
    A.add(cyl(r * 0.75, h * 0.12, 10), "M_DarkMetal", (c[0], c[1], c[2] + h * 1.3))


# ------------------------------------------------------------------ props
@asset("Props")
def SM_IceCrate(A):
    # insulated ice container 0.5 (X) x 0.4 (Y) x 0.4 (Z), origin base centre
    for y in (-0.13, 0.13):
        A.add(box(0.44, 0.06, 0.04, 0.008, base=True), "M_DarkMetal", (0, y, 0), uvs=3)
    A.add(box(0.46, 0.36, 0.275, 0.02, base=True), "M_PaintWhite", (0, 0, 0.03), uvs=2)
    for sy in (-1, 1):
        for x in (-0.15, -0.05, 0.05, 0.15):
            A.add(box(0.045, 0.02, 0.20, 0.006, base=True), "M_PaintGrey", (x, sy * 0.183, 0.07), uvs=2)
        # latches
        for x in (-0.1, 0.1):
            A.add(box(0.05, 0.012, 0.08, 0.003), "M_Steel", (x, sy * 0.199, 0.30), uvs=4)
            A.add(box(0.036, 0.018, 0.022, 0.005), "M_DarkMetal", (x, sy * 0.204, 0.325), uvs=4)
    for sx in (-1, 1):
        for sy in (-1, 1):
            A.add(box(0.06, 0.06, 0.29, 0.012, base=True), "M_PaintOrange", (sx * 0.212, sy * 0.162, 0.02), uvs=2)
        for y in (-0.07, 0.07):
            A.add(box(0.02, 0.045, 0.14, 0.006, base=True), "M_PaintGrey", (sx * 0.233, y, 0.06), uvs=2)
        # carry handles on the ends
        h = handle_u(0.17, 0.04, 0.011).tf(rot=(0, 0, 90)).tf(rot=(0, 90 * sx, 0))
        A.add(h, "M_Rubber", (sx * 0.236, 0, 0.245), uvs=2)
        for y in (-0.085, 0.085):
            A.add(box(0.012, 0.035, 0.035, 0.003), "M_Steel", (sx * 0.234, y, 0.245), uvs=4)
    # lid: gasket, frame, frosted window (white slab + ice lumps under glass)
    A.add(box(0.47, 0.37, 0.012, base=True), "M_DarkMetal", (0, 0, 0.300))
    A.add(box(0.50, 0.40, 0.055, 0.014, base=True), "M_PaintGrey", (0, 0, 0.308), uvs=2)
    A.add(box(0.40, 0.30, 0.012, 0.003, base=True), "M_PaintWhite", (0, 0, 0.362), uvs=3)
    rng = np.random.default_rng(12)
    for i in range(14):
        g = ico(1.0, 1).tf(scale=(rng.uniform(0.02, 0.04), rng.uniform(0.02, 0.04), 0.011), rot=(0, 0, rng.uniform(0, 90)))
        A.add(g, "M_PaintWhite", (rng.uniform(-0.16, 0.16), rng.uniform(-0.11, 0.11), 0.376), uvs=4)
    A.add(box(0.41, 0.31, 0.012, 0.003, base=True), "M_Glass", (0, 0, 0.385))
    for sy in (-1, 1):
        A.add(boxat(-0.225, 0.225, sy * 0.165 - 0.02, sy * 0.165 + 0.02, 0.36, 0.40, 0.006), "M_PaintGrey", uvs=2)
    for sx in (-1, 1):
        A.add(boxat(sx * 0.215 - 0.02, sx * 0.215 + 0.02, -0.15, 0.15, 0.36, 0.40, 0.006), "M_PaintGrey", uvs=2)
    for sx in (-1, 1):
        for sy in (-1, 1):
            A.add(cyl(0.008, 0.006, 6), "M_Steel", (sx * 0.215, sy * 0.165, 0.40))
    # temperature readout, label, drain valve
    A.add(boxat(0.06, 0.16, -0.196, -0.192, 0.15, 0.20), "M_Screen")
    A.add(boxat(0.05, 0.17, -0.194, -0.19, 0.14, 0.21), "M_DarkMetal")
    A.add(boxat(-0.17, -0.03, -0.1925, -0.19, 0.13, 0.21), "M_Hazard", uvs=1.5)
    A.add(cylx(0.016, 0.03, 8), "M_Steel", (0.24, 0.1, 0.09))
    A.add(box(0.012, 0.05, 0.012, 0.003), "M_PaintOrange", (0.258, 0.1, 0.09))
    A.finish(views=[{"dir": (1.0, -0.85, 0.6)}, {"dir": (-0.3, 1.0, 0.9)}])


@asset("Props")
def SM_HelmetLamp(A):
    # helmet-mount flashlight, 0.22 long along X (lens at +X), origin base centre
    u = 6
    A.add(box(0.085, 0.06, 0.010, 0.003, base=True), "M_DarkMetal", (0, 0, 0.004), uvs=u)
    for sy in (-1, 1):
        A.add(box(0.07, 0.008, 0.032, 0.003, base=True), "M_DarkMetal", (0, sy * 0.03, 0.004), uvs=u)
        A.add(box(0.05, 0.004, 0.012, 0.0, base=True), "M_Rubber", (0, sy * 0.024, 0.014), uvs=u)
    A.add(cyly(0.006, 0.086, 8), "M_Steel", (0.018, 0.0, 0.026))
    A.add(cyly(0.014, 0.014, 10, 0.003), "M_PaintOrange", (0.018, 0.046, 0.026))
    A.add(cyly(0.009, 0.006, 6), "M_Steel", (0.018, -0.042, 0.026))
    # swivel
    A.add(cyl(0.013, 0.03, 10), "M_Steel", (-0.012, 0, 0.012))
    A.add(cyly(0.017, 0.044, 12, 0.003), "M_DarkMetal", (-0.012, 0, 0.046))
    A.add(cyly(0.009, 0.054, 8), "M_PaintOrange", (-0.012, 0, 0.046))
    # body along X at z = 0.078
    zc = 0.078
    A.add(cylx(0.025, 0.125, 16, 0.004), "M_PaintWhite", (-0.03, 0, zc), uvs=u)
    for x in (-0.07, -0.052, -0.034):
        A.add(ring(0.0275, 0.02, 0.008, 16).tf(rot=(0, 90, 0)), "M_Rubber", (x - 0.004, 0, zc), uvs=u)
    A.add(boxat(-0.01, 0.022, -0.008, 0.008, zc + 0.022, zc + 0.03, 0.002), "M_DarkMetal")
    A.add(boxat(-0.004, 0.006, -0.005, 0.005, zc + 0.029, zc + 0.033), "M_PaintOrange")
    A.add(boxat(0.012, 0.018, -0.003, 0.003, zc + 0.029, zc + 0.032), "M_Screen")
    # head: flared, finned, bezel + lens
    head = lathe([(0, 0), (0.025, 0), (0.036, 0.016), (0.040, 0.022), (0.040, 0.074), (0.036, 0.078), (0.033, 0.078),
                  (0.033, 0.072), (0, 0.072)], 20, closed=False)
    A.add(head.tf(rot=(0, 90, 0)), "M_DarkMetal", (0.032, 0, zc), uvs=u)
    for x in (0.058, 0.068, 0.078, 0.088):
        A.add(ring(0.0435, 0.03, 0.004, 20).tf(rot=(0, 90, 0)), "M_Steel", (x, 0, zc), uvs=u)
    A.add(cylx(0.0325, 0.004, 20), "M_Lamp", (0.105, 0, zc))
    A.add(ring(0.041, 0.031, 0.006, 20).tf(rot=(0, 90, 0)), "M_PaintOrange", (0.104, 0, zc), uvs=u)
    # tail cap + switch + lanyard ring
    A.add(cylx(0.022, 0.02, 14, 0.003), "M_DarkMetal", (-0.098, 0, zc), uvs=u)
    A.add(cylx(0.012, 0.008, 10), "M_PaintOrange", (-0.108, 0, zc))
    A.add(torus(0.009, 0.002, 10, 5).tf(rot=(90, 0, 0)), "M_Steel", (-0.098, 0, zc + 0.028))
    # short strap through the clamp, with buckle
    pts = [(0.0, -0.16, 0.004), (0.0, -0.07, 0.008), (0.0, -0.036, 0.0185), (0.0, 0.036, 0.0185), (0.0, 0.07, 0.008),
           (0.0, 0.16, 0.004)]
    A.add(sweep(fillet(pts, 0.02, 3), profile=rect_profile(0.004, 0.03), up=(1, 0, 0)), "M_Strap", uvs=1)
    A.add(box(0.04, 0.022, 0.008, 0.002), "M_Steel", (0, 0.115, 0.008), uvs=u)
    A.add(box(0.03, 0.006, 0.01, 0.0), "M_DarkMetal", (0, 0.115, 0.009), uvs=u)
    A.add(box(0.034, 0.014, 0.007, 0.002), "M_DarkMetal", (0, -0.155, 0.005), uvs=u)
    A.finish(views=[{"dir": (1.0, -0.8, 0.5)}, {"dir": (-1.0, 0.7, 0.4)}])


def _solar_leaf(sx=0.70, sy=1.0, t=0.04):
    """One folding solar leaf lying flat, cells on +Z; returns [(Geo, mat)], centred on its mid-plane."""
    out = [(box(sx, sy, t, 0.008), "M_PaintGrey"),
           (box(sx - 0.07, sy - 0.07, 0.008).tf(loc=(0, 0, t / 2 + 0.002)), "M_SolarCell"),
           (box(sx - 0.02, 0.03, 0.02).tf(loc=(0, 0, -t / 2 - 0.008)), "M_DarkMetal")]
    for y in (-sy * 0.3, sy * 0.3):
        out.append((box(sx - 0.06, 0.035, 0.022).tf(loc=(0, y, -t / 2 - 0.01)), "M_DarkMetal"))
    for cx in (-1, 1):
        for cy in (-1, 1):
            out.append((box(0.05, 0.05, t + 0.008, 0.006).tf(loc=(cx * (sx / 2 - 0.02), cy * (sy / 2 - 0.02), 0)), "M_DarkMetal"))
    return out


@asset("Props")
def SM_PortableKit(A):
    # folded portable solar panels in a carry frame: 1.0 (X) x 0.7 (Y) x 0.25 (Z), origin base centre
    for sx in (-1, 1):
        for sy in (-1, 1):
            A.add(cyl(0.035, 0.02, 10), "M_Rubber", (sx * 0.42, sy * 0.28, 0))
    A.add(box(0.98, 0.68, 0.025, 0.008, base=True), "M_DarkMetal", (0, 0, 0.02), uvs=2)
    # three folded leaves; the top one shows its cells past the padded cover
    for i in range(3):
        z = 0.07 + i * 0.05
        A.add(box(0.92, 0.60, 0.04, 0.008), "M_PaintGrey", (0, -0.01, z), uvs=2)
        A.add(box(0.93, 0.61, 0.006), "M_SolarCell", (0, -0.01, z + (0.0 if i < 2 else 0.021)), uvs=1)
        for x in (-0.3, 0.3):
            A.add(cylx(0.012, 0.09, 8), "M_Steel", (x, 0.295 if i % 2 else -0.315, z + 0.025))
    A.add(box(0.60, 0.61, 0.022, 0.008, base=True), "M_Padding", (-0.155, -0.01, 0.193), uvs=1)
    A.add(boxat(0.165, 0.455, -0.30, 0.28, 0.1915, 0.196), "M_Glass")
    # tubular carry frame with corner bumpers
    zf = 0.125
    loop = [(-0.485, -0.335, zf), (0.485, -0.335, zf), (0.485, 0.335, zf), (-0.485, 0.335, zf)]
    A.add(sweep(fillet(loop + [loop[0]], 0.05, 4)[2:-2], r=0.014, segs=8, closed=True), "M_PaintOrange", uvs=2)
    for sx in (-1, 1):
        for sy in (-1, 1):
            A.add(box(0.07, 0.07, 0.20, 0.015, base=True), "M_DarkMetal", (sx * 0.465, sy * 0.315, 0.025), uvs=3)
        for y in (-0.15, 0.15):
            A.add(rod((sx * 0.485, y, 0.04), (sx * 0.485, y, 0.215), 0.012), "M_PaintOrange")
        A.add(rod((sx * 0.485, -0.15, 0.215), (sx * 0.485, 0.15, 0.215), 0.012), "M_PaintOrange")
    # carry handle on the -Y long side
    h = handle_u(0.26, 0.05, 0.013).tf(rot=(90, 0, 0))
    A.add(h, "M_Rubber", (0, -0.345, zf), uvs=2)
    for x in (-0.13, 0.13):
        A.add(box(0.045, 0.02, 0.05, 0.005), "M_Steel", (x, -0.348, zf), uvs=4)
    # straps with buckles
    for x in (-0.27, 0.05):
        pts = [(x, -0.325, 0.03), (x, -0.325, 0.219), (x, 0.305, 0.219), (x, 0.305, 0.03)]
        A.add(band(pts, 0.05, 0.006, (1, 0, 0), 0.02), "M_Strap")
        A.add(box(0.07, 0.05, 0.016, 0.004), "M_Steel", (x, -0.12, 0.224), uvs=4)
        A.add(box(0.05, 0.012, 0.02, 0.0), "M_DarkMetal", (x, -0.12, 0.226), uvs=4)
    # folded stand legs clipped on the +Y side, cable box and plug on top
    for k, z in enumerate((0.06, 0.10, 0.165)):
        A.add(cylx(0.014, 0.86, 8), "M_Steel", (0.0, 0.325, z))
        A.add(cylx(0.018, 0.05, 8), "M_PaintOrange", (0.41, 0.325, z))
    for x in (-0.36, 0.36):
        A.add(boxat(x - 0.015, x + 0.015, 0.305, 0.345, 0.04, 0.19, 0.004), "M_DarkMetal")
    A.add(box(0.2, 0.14, 0.035, 0.008, base=True), "M_DarkMetal", (0.33, 0.17, 0.196), uvs=3)
    A.add(box(0.07, 0.04, 0.004, base=True), "M_Screen", (0.36, 0.19, 0.231))
    A.add(cyl(0.02, 0.012, 10), "M_PaintOrange", (0.28, 0.15, 0.231))
    A.add(box(0.12, 0.05, 0.004, base=True), "M_Hazard", (0.33, -0.2, 0.196), uvs=1.5)
    A.finish(views=[{"dir": (1.0, -0.85, 0.7)}, {"dir": (-0.8, 1.0, 0.5)}])


@asset("Props")
def SM_PortablePanel(A):
    # unfolded kit: three leaves fanned, tilted 35 deg, facing +X and up; top edge about 2 m; origin ground centre
    tilt = 35.0
    st, ct = math.sin(math.radians(tilt)), math.cos(math.radians(tilt))
    n = Vector((st, 0, ct))
    zc = 2.0 - 0.35 * st
    for k, (y, yaw) in enumerate(((-1.07, -9.0), (0.0, 0.0), (1.07, 9.0))):
        xo = -0.085 if k != 1 else 0.0
        for g, m in _solar_leaf():
            A.add(g, m, (xo, y, zc), (0, tilt, yaw), uvs=1 if m == "M_SolarCell" else 2)
    for sy in (-1, 1):   # hinges between leaves
        for d in (-0.22, 0.22):
            A.add(cyl(0.016, 0.1, 8, base=False), "M_Steel", (d * ct - 0.02, sy * 0.535, zc - d * st), (0, tilt + 90, 0))
    # head bar behind the leaves + tilt knuckle
    hb = Vector((0, 0, zc)) - n * 0.07
    A.add(beam(hb + Vector((-0.03, -1.3, 0)), hb + Vector((-0.03, 1.3, 0)), 0.05, 0.05), "M_Steel")
    A.add(cyly(0.05, 0.14, 12, 0.008), "M_PaintOrange", hb + Vector((-0.03, 0, -0.01)))
    handwheel(A, (hb.x - 0.03, 0.1, hb.z - 0.01), 0.04, "y")
    # folding tripod
    hub = Vector((-0.20, 0, 1.25))
    top = hb + Vector((-0.03, 0, -0.03))
    A.add(rod(hub + Vector((0, 0, -0.55)), top, 0.028, 10), "M_Steel")
    A.add(cyl(0.05, 0.12, 12, bevel=0.008, base=False), "M_DarkMetal", hub)
    low = hub + Vector((0, 0, -0.5))
    A.add(cyl(0.045, 0.08, 12, bevel=0.008, base=False), "M_PaintOrange", low)
    feet = [Vector((0.75, 0.0, 0.0)), Vector((-0.80, 0.72, 0.0)), Vector((-0.80, -0.72, 0.0))]
    for f in feet:
        A.add(rod(hub, f + Vector((0, 0, 0.03)), 0.02, 8), "M_Steel")
        mid = hub + (f - hub) * 0.55
        A.add(rod(low, mid, 0.012), "M_DarkMetal")
        A.add(cyl(0.07, 0.03, 12, bevel=0.006), "M_Rubber", f)
        A.add(cyl(0.028, 0.06, 8), "M_PaintOrange", f + Vector((0, 0, 0.02)))
    for sy in (-1, 1):   # struts to the outer leaves and to the top edge
        A.add(rod(hub + Vector((0, sy * 0.03, 0.03)), Vector((-0.1, sy * 1.05, zc)) - n * 0.08, 0.012), "M_DarkMetal")
        A.add(rod(hub + Vector((-0.03, sy * 0.03, 0.05)), Vector((-0.25, sy * 0.4, zc + 0.3 * st)) - n * 0.05, 0.012), "M_DarkMetal")
    # cable box on the ground + cable down the mast
    bx, by = 0.55, -0.85
    A.add(box(0.42, 0.30, 0.22, 0.02, base=True), "M_PaintOrange", (bx, by, 0.03), uvs=2)
    for dx in (-0.15, 0.15):
        A.add(box(0.05, 0.3, 0.03, 0.006, base=True), "M_Rubber", (bx + dx, by, 0))
    A.add(box(0.36, 0.24, 0.02, 0.005, base=True), "M_DarkMetal", (bx, by, 0.25), uvs=3)
    A.add(handle_u(0.2, 0.05, 0.011), "M_Rubber", (bx, by, 0.27), uvs=2)
    A.add(boxat(bx + 0.211, bx + 0.215, by - 0.09, by + 0.03, 0.11, 0.19), "M_Screen")
    A.add(boxat(bx + 0.21, bx + 0.214, by + 0.05, by + 0.12, 0.08, 0.2), "M_Hazard", uvs=1.5)
    for dy in (-0.07, 0.07):
        A.add(cylx(0.025, 0.03, 10), "M_Steel", (bx - 0.22, by + dy, 0.13))
    A.add(pipe([top + Vector((0.0, 0.03, -0.1)), hub + Vector((0.04, 0.03, 0.0)), (-0.16, 0.03, 0.2), (-0.1, -0.2, 0.02),
                (0.2, -0.78, 0.02), (bx - 0.3, by - 0.07, 0.13), (bx - 0.235, by - 0.07, 0.13)], 0.012, 0.1, 6), "M_Rubber")
    # charge post with lamp
    px, py = 0.6, 0.9
    A.add(cyl(0.16, 0.03, 16, bevel=0.008), "M_DarkMetal", (px, py, 0))
    bolts(A, (px, py, 0.035), 0.12, 4, "z", 0.012, 0.012, a0=45)
    A.add(cyl(0.035, 0.95, 10), "M_PaintWhite", (px, py, 0.03), uvs=2)
    A.add(ring(0.04, 0.03, 0.12, 10), "M_Hazard", (px, py, 0.5), uvs=1.5)
    A.add(box(0.14, 0.12, 0.2, 0.015, base=True), "M_PaintGrey", (px, py, 0.95), uvs=3)
    A.add(cylx(0.03, 0.03, 10), "M_Steel", (px + 0.075, py, 1.03))
    A.add(cylx(0.018, 0.035, 8), "M_PaintOrange", (px + 0.08, py, 1.03))
    A.add(boxat(px + 0.07, px + 0.074, py - 0.04, py + 0.04, 1.08, 1.12), "M_Screen")
    lamp_post_head(A, (px, py, 1.15), 0.035, 0.06)
    A.add(pipe([(bx - 0.235, by + 0.07, 0.13), (bx - 0.32, by + 0.07, 0.1), (0.1, -0.3, 0.02), (0.3, 0.6, 0.02),
                (px - 0.12, py, 0.03), (px - 0.05, py, 0.25)], 0.012, 0.1, 6), "M_Rubber")
    A.finish(views=[{"dir": (1.0, -0.6, 0.5)}, {"dir": (-1.0, 0.7, 0.35)}, {"dir": (0.1, -1.0, 0.1)}])


# ------------------------------------------------------------------ charging point
@asset("Places")
def SM_ChargeStation(A):
    # pad 4 x 3 m, pylon at the -X edge: PYLON = (-1.75, 0), vehicle parks on the pad (+X side)
    A.add(boxat(-2.0, 2.0, -1.5, 1.5, 0.0, 0.06, 0.012), "M_PaintGrey")
    A.add(boxat(-1.2, 1.78, -1.28, 1.28, 0.06, 0.068), "M_TreadPlate")
    for sy in (-1, 1):
        A.add(boxat(-1.98, 1.98, sy * 1.39 - 0.09, sy * 1.39 + 0.09, 0.06, 0.066), "M_Hazard")
        A.add(boxat(-0.9, 1.6, sy * 0.72 - 0.04, sy * 0.72 + 0.04, 0.068, 0.072), "M_PaintWhite")
        for x in (-1.85, 0.0, 1.85):
            A.add(cyl(0.03, 0.02, 6), "M_Steel", (x, sy * 1.45, 0.06))
    for sx in (-1, 1):
        A.add(boxat(sx * 1.89 - 0.09, sx * 1.89 + 0.09, -1.3, 1.3, 0.06, 0.066), "M_Hazard")
    # wheel stop near the pylon
    A.add(prism([(-1.12, 0.068), (-0.9, 0.068), (-0.96, 0.17), (-1.06, 0.17)], 1.9, 0.01), "M_PaintOrange")
    for y in (-0.7, 0.0, 0.7):
        A.add(boxat(-0.955, -0.93, y - 0.12, y + 0.12, 0.09, 0.15), "M_Hazard", (0, 0, 0), uvs=1.0)
    # pylon
    PX = -1.75
    A.add(box(0.5, 0.5, 0.22, 0.03, base=True), "M_DarkMetal", (PX, 0, 0.06))
    bolts(A, (PX, 0, 0.285), 0.3, 4, "z", 0.025, 0.03, a0=45)
    col = prism([(-0.16, 0.28), (0.16, 0.28), (0.12, 2.15), (-0.12, 2.15)], 0.30, 0.02)
    A.add(col, "M_PaintWhite", (PX, 0, 0))
    A.add(boxat(PX - 0.165, PX + 0.165, -0.155, 0.155, 0.6, 0.78, 0.01), "M_PaintOrange")
    A.add(boxat(PX - 0.15, PX + 0.15, -0.156, 0.156, 1.72, 1.8), "M_Hazard")
    A.add(boxat(PX + 0.125, PX + 0.15, -0.11, 0.11, 1.28, 1.6, 0.006), "M_DarkMetal")
    scr = boxat(PX + 0.15, PX + 0.154, -0.09, 0.09, 1.34, 1.56).fit_uv()
    A.add(scr, "M_Screen")
    for i, m in enumerate(("M_PaintOrange", "M_Steel", "M_Steel")):
        A.add(cylx(0.022, 0.02, 10), m, (PX + 0.155, -0.06 + i * 0.06, 1.2))
    ventsx(A, PX - 0.15, -0.1, 0.1, 0.9, 8, 0.05, -1)
    # head with two cable arms, connectors parked in side holsters
    A.add(boxat(PX - 0.2, PX + 0.2, -0.32, 0.32, 2.15, 2.36, 0.03), "M_PaintGrey")
    A.add(boxat(PX + 0.2, PX + 0.21, -0.25, 0.25, 2.2, 2.3), "M_Lamp")
    lamp_post_head(A, (PX, 0, 2.36), 0.07, 0.11)
    A.add(cyl(0.006, 0.3, 5), "M_Steel", (PX - 0.14, 0.24, 2.36))
    for sy in (-1, 1):
        root = Vector((PX + 0.05, sy * 0.3, 2.26)); tip = Vector((-0.85, sy * 0.95, 2.42))
        A.add(cyl(0.05, 0.12, 10, bevel=0.01, base=False), "M_DarkMetal", root + Vector((0, sy * 0.04, 0)))
        A.add(rod(root, tip, 0.03, 8), "M_PaintOrange")
        A.add(rod(root + Vector((0, 0, -0.3)), root + (tip - root) * 0.6, 0.016), "M_Steel")
        A.add(cyl(0.045, 0.07, 10, bevel=0.008, base=False), "M_DarkMetal", tip)
        hol = Vector((PX + 0.02, sy * 0.2, 1.12))
        A.add(boxat(hol.x - 0.07, hol.x + 0.07, hol.y - 0.045, hol.y + 0.045, hol.z - 0.1, hol.z + 0.02, 0.01), "M_DarkMetal")
        plug = hol + Vector((0.0, sy * 0.01, 0.0))
        A.add(cyl(0.032, 0.2, 10, bevel=0.006), "M_PaintOrange", plug + Vector((0, 0, -0.02)), (0, 0, 0))
        A.add(cyl(0.024, 0.06, 10), "M_Steel", plug + Vector((0, 0, -0.07)))
        A.add(handle_u(0.09, 0.05, 0.008).tf(rot=(90 * -sy, 0, 0)), "M_DarkMetal", plug + Vector((0, sy * 0.03, 0.09)), uvs=3)
        cable = [tip + Vector((0, 0, -0.03)), tip + Vector((0.0, 0, -0.5)), Vector((-1.15, sy * 0.8, 1.0)),
                 Vector((-1.45, sy * 0.45, 0.95)), plug + Vector((0.0, sy * 0.06, 0.42)), plug + Vector((0, 0, 0.18))]
        A.add(pipe(cable, 0.02, 0.25, 7, 5), "M_Rubber")
    # power cabinet beside the pylon
    cx0, cx1, cy0, cy1 = -1.97, -1.4, 0.55, 1.3
    for x in (cx0 + 0.08, cx1 - 0.08):
        A.add(boxat(x - 0.05, x + 0.05, cy0 + 0.03, cy1 - 0.03, 0.06, 0.14), "M_DarkMetal")
    A.add(boxat(cx0, cx1, cy0, cy1, 0.14, 1.45, 0.03), "M_PaintGrey")
    A.add(boxat(cx0 - 0.02, cx1 + 0.02, cy0 - 0.02, cy1 + 0.02, 1.45, 1.5, 0.012), "M_PaintWhite")
    for i in range(7):
        A.add(boxat(cx0 + 0.06, cx1 - 0.06, cy0 + 0.08 + i * 0.09, cy0 + 0.11 + i * 0.09, 1.5, 1.58), "M_DarkMetal")
    for k, (ya, yb) in enumerate(((cy0 + 0.03, 0.915), (0.935, cy1 - 0.03))):
        A.add(boxat(cx1, cx1 + 0.015, ya, yb, 0.2, 1.4, 0.004), "M_PaintWhite")
        ventsx(A, cx1 + 0.015, ya + 0.05, yb - 0.05, 0.28, 6, 0.05, 1)
        A.add(boxat(cx1 + 0.015, cx1 + 0.04, (yb if k == 0 else ya) + (-0.06 if k == 0 else 0.03), (yb if k == 0 else ya) + (-0.03 if k == 0 else 0.06), 0.75, 0.93, 0.006), "M_Steel")
    A.add(boxat(cx1 + 0.015, cx1 + 0.019, 0.62, 0.86, 1.05, 1.25), "M_Hazard")
    A.add(boxat(cx1 + 0.015, cx1 + 0.02, 0.98, 1.22, 1.08, 1.24).fit_uv(), "M_Screen")
    vents(A, cx0 + 0.08, cx1 - 0.08, cy1, 0.4, 10, 0.06, 1)
    for i, y in enumerate((0.4, 0.33)):
        A.add(pipe([(cx0 + 0.2 + i * 0.12, cy0, 0.3 + i * 0.1), (cx0 + 0.2 + i * 0.12, y, 0.3 + i * 0.1),
                    (cx0 + 0.2 + i * 0.12, y, 0.12), (PX - 0.05 + i * 0.1, 0.24, 0.12)], 0.03, 0.08, 8), "M_Steel" if i else "M_PaintOrange")
    # bollards guarding the pylon side
    for (x, y) in ((-1.25, -1.2), (-1.75, -0.75)):
        A.add(cyl(0.06, 0.8, 10, bevel=0.01), "M_PaintOrange", (x, y, 0.06))
        A.add(ring(0.065, 0.05, 0.14, 10), "M_Hazard", (x, y, 0.6), uvs=1.5)
        A.add(cyl(0.09, 0.03, 10), "M_DarkMetal", (x, y, 0.06))
    A.finish(views=[{"dir": (1.0, -0.8, 0.55)}, {"dir": (-0.9, 1.0, 0.45)}, {"dir": (1.0, 0.1, 0.25)}])


# ------------------------------------------------------------------ robot
def _track_path():
    """Closed track centre-line in XZ: rear sprocket + front idler."""
    rc, rr = (-0.39, 0.19), 0.17
    fc, fr = (0.40, 0.17), 0.15
    pts = []
    for i in range(13):
        a = math.radians(90 + 180 * i / 12)
        pts.append((rc[0] + rr * math.cos(a), rc[1] + rr * math.sin(a)))
    for i in range(13):
        a = math.radians(-90 + 180 * i / 12)
        pts.append((fc[0] + fr * math.cos(a), fc[1] + fr * math.sin(a)))
    return pts, rc, rr, fc, fr


@asset("Vehicles")
def SM_Robot(A):
    # tracked site work robot, front = +X. SHOULDER pivot (0.15, 0, 1.05) (arm = SM_RobotArm, rotates about Y),
    # RACK top surface z = 0.75, centre x = -0.37. Eye strip at z = 1.45.
    pts, rc, rr, fc, fr = _track_path()
    for sy in (-1, 1):
        y = sy * 0.31
        path = [(p[0], y, p[1]) for p in pts]
        A.add(sweep(path, profile=rect_profile(0.03, 0.16), up=(0, 1, 0), closed=True), "M_Rubber")
        # tread lugs
        n = len(pts)
        acc = 0.0; nxt = 0.0
        for i in range(n):
            a = Vector((pts[i][0], pts[i][1])); b = Vector((pts[(i + 1) % n][0], pts[(i + 1) % n][1]))
            L = (b - a).length
            while nxt <= acc + L:
                t = (nxt - acc) / L
                p = a + (b - a) * t
                tx, tz = (b - a).normalized()
                nx, nz = tz, -tx
                if nx * (p.x - 0.0) + nz * (p.y - 0.18) < 0:
                    nx, nz = -nx, -nz
                A.add(box(0.028, 0.17, 0.022), "M_Rubber", (p.x + nx * 0.02, y, p.y + nz * 0.02),
                      (0, -math.degrees(math.atan2(tz, tx)), 0))
                nxt += 0.062
            acc += L
        # running gear
        A.add(cyly(rr - 0.016, 0.13, 16, 0.01), "M_Steel", (rc[0], y, rc[1]))
        A.add(cyly(fr - 0.016, 0.13, 16, 0.01), "M_Steel", (fc[0], y, fc[1]))
        for (c, r) in ((rc, 0.075), (fc, 0.06)):
            A.add(cyly(r, 0.03, 12, 0.006), "M_PaintOrange", (c[0], y + sy * 0.07, c[1]))
            bolts(A, (c[0], y + sy * 0.086, c[1]), r * 0.62, 5, "y", 0.01, 0.012, "M_DarkMetal")
        for x in (-0.19, 0.0, 0.19):
            A.add(cyly(0.062, 0.14, 12, 0.008), "M_DarkMetal", (x, y, 0.097))
            A.add(cyly(0.03, 0.15, 8), "M_Steel", (x, y, 0.097))
        A.add(boxat(-0.34, 0.36, y - 0.045, y + 0.045, 0.14, 0.27, 0.015), "M_PaintGrey")
        A.add(boxat(-0.30, 0.32, y + sy * 0.075 - 0.008, y + sy * 0.075 + 0.008, 0.15, 0.25, 0.004), "M_PaintOrange")
        A.add(boxat(-0.28, 0.30, y + sy * 0.083 - 0.003, y + sy * 0.083 + 0.003, 0.215, 0.24), "M_Hazard", uvs=1.0)
        for x in (-0.19, 0.0, 0.19):
            A.add(rod((x, y + sy * 0.05, 0.097), (x, y + sy * 0.05, 0.2), 0.014), "M_DarkMetal")
        # mudguard
        A.add(boxat(-0.50, 0.50, sy * 0.225, sy * 0.40, 0.385, 0.40, 0.005), "M_PaintWhite")
        A.add(boxat(-0.50, 0.50, sy * 0.395, sy * 0.405, 0.365, 0.40), "M_PaintOrange")
        g = seg_box((0.50, 0.3925), (0.575, 0.32), 0.175, 0.012, 0.004, sy * 0.3125)
        A.add(g, "M_PaintWhite")
        g = seg_box((-0.50, 0.3925), (-0.58, 0.33), 0.175, 0.012, 0.004, sy * 0.3125)
        A.add(g, "M_PaintWhite")
    # hull
    A.add(boxat(-0.50, 0.50, -0.225, 0.225, 0.13, 0.40, 0.03), "M_PaintWhite")
    A.add(boxat(-0.46, 0.46, -0.21, 0.21, 0.40, 0.43, 0.008), "M_PaintGrey")
    A.add(boxat(-0.3, 0.3, -0.18, 0.18, 0.10, 0.14, 0.01), "M_DarkMetal")
    # nose: bumper, hazard strip, work lamps, tow eye, range sensor
    A.add(boxat(0.50, 0.555, -0.22, 0.22, 0.17, 0.27, 0.015), "M_DarkMetal")
    A.add(boxat(0.555, 0.56, -0.2, 0.2, 0.19, 0.25), "M_Hazard", uvs=1.0)
    for sy in (-1, 1):
        A.add(boxat(0.50, 0.525, sy * 0.15 - 0.05, sy * 0.15 + 0.05, 0.3, 0.37, 0.008), "M_DarkMetal")
        A.add(boxat(0.525, 0.531, sy * 0.15 - 0.04, sy * 0.15 + 0.04, 0.31, 0.36), "M_Lamp")
    A.add(cylx(0.03, 0.03, 10), "M_DarkMetal", (0.51, 0, 0.335))
    A.add(cylx(0.02, 0.035, 10), "M_Glass", (0.513, 0, 0.335))
    A.add(torus(0.03, 0.009, 10, 5).tf(rot=(90, 0, 0)), "M_PaintOrange", (0.58, 0, 0.22))
    # tail: battery pack with fins, lamps, charge port
    A.add(boxat(-0.565, -0.50, -0.19, 0.19, 0.17, 0.37, 0.012), "M_PaintOrange")
    for i in range(7):
        y = -0.15 + i * 0.05
        A.add(boxat(-0.585, -0.565, y - 0.008, y + 0.008, 0.19, 0.35), "M_DarkMetal")
    for sy in (-1, 1):
        A.add(boxat(-0.572, -0.565, sy * 0.175 - 0.012, sy * 0.175 + 0.012, 0.3, 0.35), "M_Lamp")
    A.add(cyl(0.03, 0.025, 10), "M_Steel", (-0.42, -0.15, 0.43))
    A.add(cyl(0.02, 0.03, 8), "M_PaintOrange", (-0.42, -0.15, 0.43))
    # deck details
    for sy in (-1, 1):
        A.add(handle_u(0.2, 0.04, 0.009), "M_Steel", (0.32, sy * 0.17, 0.43), uvs=3)
    A.add(boxat(0.22, 0.42, -0.1, 0.1, 0.43, 0.445, 0.004), "M_TreadPlate")
    # turret ring + torso column
    TX = -0.02
    A.add(cyl(0.2, 0.05, 20, bevel=0.012), "M_DarkMetal", (TX, 0, 0.43))
    bolts(A, (TX, 0, 0.485), 0.175, 10, "z", 0.01, 0.012)
    A.add(cyl(0.16, 0.05, 20, bevel=0.01), "M_Steel", (TX, 0, 0.47))
    torso = prism([(-0.16, 0.51), (0.13, 0.51), (0.13, 1.16), (0.07, 1.24), (-0.11, 1.24), (-0.17, 1.12)], 0.30, 0.025)
    A.add(torso, "M_PaintWhite", (TX, 0, 0))
    fx = TX + 0.13    # torso front face x = 0.11
    A.add(boxat(fx, fx + 0.014, -0.115, 0.115, 0.56, 0.90, 0.005), "M_PaintOrange")
    A.add(boxat(fx + 0.014, fx + 0.018, -0.075, 0.075, 0.74, 0.86).fit_uv(), "M_Screen")
    ventsx(A, fx + 0.014, -0.08, 0.08, 0.59, 4, 0.03, 1)
    A.add(boxat(fx + 0.014, fx + 0.018, -0.1, 0.1, 0.875, 0.895), "M_Hazard", uvs=1.0)
    for sy in (-1, 1):
        ys = sy * 0.15
        A.add(boxat(TX - 0.12, TX + 0.09, ys - 0.006, ys + 0.006, 0.58, 1.08, 0.004), "M_PaintGrey", (0, sy * 0.005, 0))
        h = handle_u(0.22, 0.04, 0.009).tf(rot=(0, 90, 0)).tf(rot=(-90 * sy, 0, 0))
        A.add(h, "M_Steel", (TX - 0.02, ys + sy * 0.01, 0.85), uvs=3)
        A.add(cyl(0.012, 0.012, 6), "M_Steel", (TX + 0.06, ys + sy * 0.012, 1.02), (-90 * sy, 0, 0))
        A.add(cyl(0.012, 0.012, 6), "M_Steel", (TX - 0.09, ys + sy * 0.012, 1.02), (-90 * sy, 0, 0))
        # umbilical from torso to hull
        A.add(pipe([(TX - 0.1, ys + sy * 0.01, 0.62), (TX - 0.1, sy * 0.2, 0.6), (TX - 0.16, sy * 0.2, 0.47),
                    (TX - 0.24, sy * 0.19, 0.44)], 0.014, 0.05, 6), "M_Rubber")
    bx = TX - 0.17   # torso back
    A.add(boxat(bx - 0.025, bx + 0.01, -0.11, 0.11, 0.84, 1.1, 0.008), "M_PaintGrey")
    ventsx(A, bx - 0.025, -0.09, 0.09, 0.87, 6, 0.035, -1)
    # SHOULDER mount: block + clevis ears + pin, pivot axis Y at (0.15, 0, 1.05)
    SX, SZ = 0.15, 1.05
    A.add(boxat(fx - 0.005, fx + 0.02, -0.105, 0.105, SZ - 0.085, SZ + 0.085, 0.01), "M_DarkMetal")
    for sy in (-1, 1):
        A.add(boxat(fx + 0.01, SX, sy * 0.078 - 0.012, sy * 0.078 + 0.012, SZ - 0.055, SZ + 0.055), "M_Steel")
        A.add(cyly(0.055, 0.024, 16), "M_Steel", (SX, sy * 0.078, SZ))
        A.add(cyly(0.03, 0.02, 10, 0.004), "M_PaintOrange", (SX, sy * 0.098, SZ))
    A.add(cyly(0.018, 0.19, 10), "M_DarkMetal", (SX, 0, SZ))
    bolts(A, (fx + 0.02, 0, SZ), 0.092, 4, "x", 0.01, 0.012, a0=45)
    # neck + head with eye strip at z 1.45
    A.add(cyl(0.05, 0.13, 12), "M_DarkMetal", (TX, 0, 1.24))
    for z in (1.26, 1.29, 1.32):
        A.add(ring(0.062, 0.04, 0.016, 12), "M_Rubber", (TX, 0, z))
    HX = 0.0
    A.add(box(0.25, 0.34, 0.17, 0.03), "M_PaintWhite", (HX, 0, 1.45))
    A.add(boxat(HX + 0.115, HX + 0.135, -0.155, 0.155, 1.395, 1.505, 0.008), "M_DarkMetal")
    A.add(boxat(HX + 0.135, HX + 0.141, -0.135, 0.135, 1.43, 1.47), "M_Lamp")
    A.add(boxat(HX + 0.02, HX + 0.16, -0.165, 0.165, 1.50, 1.52, 0.006), "M_PaintOrange")
    for sy in (-1, 1):
        A.add(cyly(0.05, 0.03, 12, 0.006), "M_DarkMetal", (HX, sy * 0.18, 1.45))
        A.add(cyly(0.028, 0.012, 10), "M_PaintOrange", (HX, sy * 0.198, 1.45))
        A.add(cylx(0.018, 0.02, 8), "M_DarkMetal", (HX + 0.14, sy * 0.105, 1.41))
        A.add(cylx(0.012, 0.022, 8), "M_Glass", (HX + 0.142, sy * 0.105, 1.41))
    A.add(boxat(HX - 0.135, HX - 0.125, -0.1, 0.1, 1.40, 1.50, 0.003), "M_PaintGrey")
    A.add(cyl(0.022, 0.03, 8), "M_DarkMetal", (HX - 0.07, 0.11, 1.535))
    A.add(cyl(0.005, 0.2, 5, r2=0.003), "M_Steel", (HX - 0.07, 0.11, 1.56))
    A.add(cyl(0.02, 0.015, 8), "M_DarkMetal", (HX - 0.05, -0.1, 1.535))
    A.add(cyl(0.016, 0.03, 8, r2=0.01), "M_Lamp", (HX - 0.05, -0.1, 1.55))
    # carrying RACK on the back: top surface z = 0.75, x -0.56..-0.18, y +-0.30
    A.add(boxat(-0.56, -0.18, -0.30, 0.30, 0.715, 0.735, 0.004), "M_DarkMetal")
    A.add(boxat(-0.55, -0.19, -0.29, 0.29, 0.735, 0.75), "M_TreadPlate")
    for sy in (-1, 1):
        A.add(beam((-0.44, sy * 0.16, 0.43), (-0.44, sy * 0.16, 0.715), 0.035), "M_DarkMetal")
        A.add(rod((-0.2, sy * 0.16, 0.45), (-0.52, sy * 0.25, 0.715), 0.012), "M_Steel")
        A.add(rod((-0.44, sy * 0.16, 0.5), (-0.25, sy * 0.25, 0.715), 0.012), "M_Steel")
        A.add(torus(0.022, 0.006, 8, 4).tf(rot=(90, 0, 0)), "M_Steel", (-0.37, sy * 0.305, 0.72))
    A.add(rod((-0.44, -0.16, 0.6), (-0.44, 0.16, 0.6), 0.012), "M_Steel")
    rail = [(-0.2, -0.29, 0.75), (-0.2, -0.29, 0.81), (-0.55, -0.29, 0.81), (-0.55, 0.29, 0.81), (-0.2, 0.29, 0.81), (-0.2, 0.29, 0.75)]
    A.add(pipe(rail, 0.01, 0.03, 6, 3), "M_PaintOrange")
    for (x, y) in ((-0.55, -0.29), (-0.55, 0.29), (-0.55, 0.0), (-0.375, -0.29), (-0.375, 0.29)):
        A.add(rod((x, y, 0.75), (x, y, 0.81), 0.008, 5), "M_Steel")
    A.add(boxat(-0.565, -0.56, -0.12, 0.12, 0.715, 0.75), "M_Hazard", uvs=1.0)
    A.finish(views=[{"dir": (1.0, -0.8, 0.45)}, {"dir": (-1.0, 0.8, 0.5)}, {"dir": (0.02, -1.0, 0.05)}])


@asset("Vehicles")
def SM_RobotArm(A):
    # work arm, origin = shoulder pivot (axis Y). Bent working pose, reaches about 0.93 m along +X, slightly down.
    E = (0.42, 0.17)      # elbow (x, z)
    W = (0.78, -0.08)     # wrist
    A.add(cyly(0.046, 0.11, 16, 0.006), "M_DarkMetal")
    A.add(cyly(0.03, 0.125, 10), "M_Steel")
    # upper arm
    A.add(seg_box((0.02, 0.008), (0.40, 0.162), 0.10, 0.075, 0.012), "M_PaintWhite", uvs=2)
    A.add(seg_box((0.10, 0.04), (0.33, 0.134), 0.108, 0.05, 0.006), "M_PaintOrange", uvs=2)
    a_up = math.atan2(E[1], E[0])
    nx, nz = -math.sin(a_up), math.cos(a_up)
    for t in (0.3, 0.5, 0.7):
        for sy in (-1, 1):
            A.add(cyly(0.008, 0.008, 6), "M_Steel", (E[0] * t, sy * 0.056, E[1] * t))
    # actuator under the upper arm
    p0 = Vector((0.07, 0, -0.045)); p1 = Vector((0.36, 0, 0.085))
    A.add(rod(p0, p0 + (p1 - p0) * 0.6, 0.02, 8), "M_DarkMetal")
    A.add(rod(p0 + (p1 - p0) * 0.55, p1, 0.011, 6), "M_Steel")
    A.add(cyly(0.018, 0.05, 8), "M_Steel", p0)
    A.add(cyly(0.016, 0.05, 8), "M_Steel", p1)
    A.add(seg_box((0.03, -0.01), (0.075, -0.05), 0.04, 0.03, 0.004), "M_DarkMetal")
    # elbow
    A.add(cyly(0.052, 0.115, 16, 0.006), "M_DarkMetal", (E[0], 0, E[1]))
    A.add(cyly(0.034, 0.13, 12, 0.004), "M_PaintOrange", (E[0], 0, E[1]))
    bolts(A, (E[0], 0.066, E[1]), 0.022, 4, "y", 0.006, 0.008, "M_Steel")
    # forearm
    A.add(seg_box((0.44, 0.156), (0.76, -0.066), 0.08, 0.062, 0.01), "M_PaintGrey", uvs=2)
    A.add(seg_box((0.52, 0.1), (0.70, -0.025), 0.086, 0.035, 0.005), "M_PaintWhite", uvs=2)
    A.add(seg_box((0.60, 0.07), (0.66, 0.028), 0.03, 0.08, 0.004), "M_Hazard", uvs=1.0)
    A.add(pipe([(0.05, 0.058, 0.05), (0.2, 0.066, 0.13), (0.42, 0.072, 0.245), (0.6, 0.05, 0.1), (0.72, 0.045, -0.01)],
               0.009, 0.08, 6, 4), "M_Rubber")
    A.add(pipe([(0.1, -0.058, 0.07), (0.42, -0.072, 0.24), (0.7, -0.045, 0.005)], 0.007, 0.08, 6, 4), "M_PaintOrange")
    # wrist + gripper along the hand direction
    d = Vector((0.14, 0, -0.08)).normalized()
    up = Vector((-d.z, 0, d.x))
    Wv = Vector((W[0], 0, W[1]))
    A.add(cyl(0.04, 0.05, 14, bevel=0.006, base=False), "M_Steel", Wv, zdir(d))
    A.add(cyl(0.046, 0.014, 14, base=False), "M_PaintOrange", Wv - d * 0.012, zdir(d))
    palm = Wv + d * 0.055
    ang = -math.degrees(math.atan2(d.z, d.x))
    A.add(box(0.06, 0.10, 0.06, 0.008), "M_DarkMetal", palm, (0, ang, 0))
    A.add(cyl(0.012, 0.016, 8), "M_Lamp", palm + up * 0.03, zdir(up))
    A.add(cyl(0.016, 0.03, 8, base=False), "M_DarkMetal", palm + up * 0.02 - d * 0.02, zdir(d))
    for sy in (-1, 1):
        f = [palm + d * 0.02 + Vector((0, sy * 0.04, 0)), palm + d * 0.075 + Vector((0, sy * 0.062, 0)),
             palm + d * 0.135 + Vector((0, sy * 0.018, 0))]
        A.add(sweep(f, profile=rect_profile(0.016, 0.04), up=tuple(up)), "M_PaintOrange")
        A.add(cyl(0.014, 0.048, 8, base=False), "M_Steel", f[0], zdir(up))
        A.add(cyl(0.011, 0.046, 8, base=False), "M_Steel", f[1], zdir(up))
        A.add(box(0.035, 0.008, 0.042, 0.002), "M_Rubber", f[2] - d * 0.015 - Vector((0, sy * 0.008, 0)), (0, ang, sy * -36))
    A.add(rod(palm - up * 0.02, palm + d * 0.09 - up * 0.02, 0.008), "M_Steel")
    A.finish(views=[{"dir": (0.6, -1.0, 0.4)}, {"dir": (1.0, 0.6, 0.6)}])


# ------------------------------------------------------------------ refinery
@asset("Places")
def SM_Refinery(A):
    # Ice intake hopper on +X (mouth near (5.5, 0, 1.2)); fuel stand on -X (near (-6.5, 0, 1.0)).
    A.add(boxat(-6.0, 6.0, -4.5, 4.5, 0.18, 0.42, 0.03), "M_PaintGrey")
    A.add(boxat(-5.8, 5.8, -4.3, 4.3, 0.42, 0.435), "M_TreadPlate")
    for y in (-3.8, 0.0, 3.8):
        A.add(boxat(-6.3, 6.3, y - 0.14, y + 0.14, 0.0, 0.2, 0.03), "M_DarkMetal")
    for sy in (-1, 1):
        A.add(boxat(-5.98, 5.98, sy * 4.4 - 0.1, sy * 4.4 + 0.1, 0.42, 0.44), "M_Hazard")
    # two product tanks
    for sy in (-1, 1):
        cx, cy = -2.6, sy * 2.2
        A.add(capsule(1.25, 6.0, 0.7, 28), "M_PaintWhite", (cx, cy, 0.95))
        for z in (1.8, 4.0, 6.1):
            A.add(ring(1.285, 1.2, 0.14, 28), "M_PaintOrange", (cx, cy, z))
        for k in range(4):
            a = math.radians(45 + k * 90)
            A.add(beam((cx + 1.1 * math.cos(a), cy + 1.1 * math.sin(a), 0.43), (cx + 0.95 * math.cos(a), cy + 0.95 * math.sin(a), 1.5), 0.12), "M_DarkMetal")
        A.add(cyl(0.3, 0.16, 14, bevel=0.02), "M_Steel", (cx, cy, 6.9))
        bolts(A, (cx, cy, 7.07), 0.24, 8, "z")
        lamp_post_head(A, (cx + 0.5, cy, 6.85), 0.07, 0.12)
        A.add(boxat(cx + 1.2, cx + 1.3, cy - 0.3, cy + 0.3, 2.4, 3.2), "M_Hazard")
        A.add(boxat(cx + 1.22, cx + 1.3, cy - 0.06, cy + 0.06, 3.4, 5.6), "M_Screen")
    ladder(A, (-2.6, -0.92, 0.45), (-2.6, -0.92, 6.8), (1, 0, 0))
    # distillation column with platform
    A.add(cyl(0.62, 8.2, 24, bevel=0.03), "M_Steel", (1.2, 2.7, 0.43))
    for z in (1.5, 2.6, 3.7, 4.8, 5.9, 7.0):
        A.add(ring(0.7, 0.6, 0.1, 24), "M_DarkMetal", (1.2, 2.7, z))
    A.add(cyl(1.25, 0.08, 20), "M_TreadPlate", (1.2, 2.7, 7.4))
    handrail(A, [(1.2 + 1.2 * math.cos(math.radians(a)), 2.7 + 1.2 * math.sin(math.radians(a)), 7.48) for a in range(0, 361, 45)], 0.9, 0.02, post_every=9)
    A.add(cyl(0.2, 0.9, 12, r2=0.12), "M_PaintOrange", (1.2, 2.7, 8.63))
    lamp_post_head(A, (1.2, 2.7, 9.5), 0.09, 0.16)
    ladder(A, (1.2, 1.98, 0.45), (1.2, 1.98, 7.4), (1, 0, 0))
    # process block with vents, screen, door
    A.add(boxat(0.4, 3.4, -1.9, 1.0, 0.43, 4.0, 0.06), "M_PaintWhite")
    A.add(boxat(0.35, 3.45, -1.95, 1.05, 4.0, 4.15, 0.03), "M_PaintOrange")
    vents(A, 0.8, 3.0, -1.9, 2.2, 12, 0.1, -1)
    ventsx(A, 0.4, -1.5, 0.6, 2.4, 10, 0.1, -1)
    A.add(boxat(0.37, 0.4, -1.3, -0.4, 0.5, 2.1, 0.01), "M_PaintGrey")
    A.add(boxat(0.33, 0.37, -0.55, -0.48, 1.1, 1.4), "M_Steel")
    A.add(boxat(0.385, 0.4, 0.0, 0.7, 1.2, 1.7).fit_uv(), "M_Screen")
    for (x, y) in ((1.0, -0.5), (2.6, -0.5)):
        A.add(cyl(0.28, 0.9, 14, bevel=0.03), "M_DarkMetal", (x, y, 4.15))
        A.add(ring(0.33, 0.24, 0.08, 14), "M_Steel", (x, y, 5.0))
    # radiators on the -Y side
    for i in range(3):
        x0 = -0.8 + i * 2.1
        A.add(boxat(x0, x0 + 1.9, -4.3, -4.2, 1.0, 5.2, 0.02), "M_PaintGrey")
        for k in range(14):
            A.add(boxat(x0 + 0.08 + k * 0.128, x0 + 0.12 + k * 0.128, -4.36, -4.14, 1.1, 5.1), "M_Steel")
        for x in (x0 + 0.1, x0 + 1.8):
            A.add(beam((x, -4.25, 0.43), (x, -4.25, 1.0), 0.1), "M_DarkMetal")
            A.add(rod((x, -4.2, 3.4), (x, -3.0, 0.45), 0.035), "M_DarkMetal")
    # pipe runs
    A.add(pipe([(-2.6, 2.2, 7.1), (-2.6, 2.2, 7.6), (-0.4, 2.7, 7.6), (-0.4, 2.7, 6.4), (0.6, 2.7, 6.4)], 0.09, 0.3, 10), "M_Steel")
    A.add(pipe([(-2.6, -2.2, 7.1), (-2.6, -2.2, 7.7), (-2.6, 1.0, 7.7), (-2.6, 2.0, 7.3)], 0.07, 0.3, 8), "M_PaintOrange")
    A.add(pipe([(1.9, 1.0, 3.0), (1.9, 1.6, 3.0), (1.9, 1.6, 2.0), (1.5, 2.2, 2.0)], 0.1, 0.25, 10), "M_Steel")
    A.add(pipe([(-1.35, 2.2, 1.4), (-0.6, 2.2, 1.4), (-0.6, -3.2, 1.4), (-0.6, -3.2, 0.7), (1.0, -3.6, 0.7)], 0.06, 0.2, 8), "M_PaintOrange")
    A.add(pipe([(0.4, -1.0, 3.2), (-0.5, -1.0, 3.2), (-0.5, -1.6, 3.2), (-1.5, -1.9, 3.2)], 0.08, 0.2, 8), "M_Steel")
    handwheel(A, (-0.6, 0.4, 1.5), 0.12, "x")
    handwheel(A, (-0.4, 2.7, 6.9), 0.12, "x")
    # ice hopper, chute and feed conveyor on +X
    A.add(prism([(4.3, 0.75), (6.25, 1.0), (6.25, 1.45), (4.3, 2.7)], 2.6, 0.04), "M_DarkMetal")
    A.add(prism([(4.5, 2.72), (6.2, 1.62), (6.3, 1.72), (4.5, 2.9)], 2.8, 0.02), "M_PaintOrange")
    for sy in (-1, 1):
        A.add(prism([(4.3, 0.75), (6.3, 1.0), (6.3, 2.2), (4.3, 3.3)], 0.08, 0.01), "M_PaintGrey", (0, sy * 1.36, 0))
        A.add(beam((6.1, sy * 1.2, 0.43), (6.1, sy * 1.2, 1.0), 0.14), "M_DarkMetal")
        A.add(beam((4.5, sy * 1.2, 0.43), (4.5, sy * 1.2, 0.8), 0.14), "M_DarkMetal")
    A.add(boxat(6.25, 6.3, -1.3, 1.3, 1.0, 1.3), "M_Hazard")
    A.add(seg_box((8.1, 0.04), (6.3, 1.0), 2.4, 0.1), "M_TreadPlate")
    for sy in (-1, 1):
        A.add(seg_box((8.1, 0.1), (6.3, 1.06), 0.08, 0.16, y=sy * 1.2), "M_PaintOrange")
    A.add(seg_box((4.6, 2.3), (2.4, 4.6), 0.9, 0.28, 0.03), "M_PaintGrey")
    A.add(seg_box((4.6, 2.46), (2.4, 4.76), 0.7, 0.05), "M_Rubber")
    for t in (0.2, 0.5, 0.8):
        x = 4.6 - 2.2 * t
        for y in (-0.5, 0.5):
            A.add(beam((x, y, 0.43), (x, y, 2.1 + 2.3 * t), 0.08), "M_DarkMetal")
    A.add(boxat(1.6, 2.6, -0.6, 0.6, 4.15, 5.0, 0.04), "M_PaintOrange")
    # fuel dispensing stand on -X
    A.add(boxat(-7.0, -6.1, -0.6, 0.6, 0.0, 0.12, 0.02), "M_DarkMetal")
    A.add(boxat(-6.9, -6.25, -0.5, 0.5, 0.12, 1.75, 0.04), "M_PaintWhite")
    A.add(boxat(-6.92, -6.23, -0.52, 0.52, 1.75, 1.84, 0.02), "M_PaintOrange")
    A.add(boxat(-6.915, -6.9, -0.3, 0.3, 1.15, 1.55).fit_uv(), "M_Screen")
    A.add(boxat(-6.915, -6.9, -0.45, 0.45, 0.25, 0.4), "M_Hazard")
    A.add(torus(0.36, 0.09, 18, 8).tf(rot=(0, 90, 0)), "M_Rubber", (-6.98, 0, 0.82))
    A.add(cylx(0.2, 0.2, 14, 0.02), "M_PaintOrange", (-6.98, 0, 0.82))
    A.add(pipe([(-6.98, 0.36, 0.82), (-7.1, 0.5, 0.5), (-7.05, 0.75, 0.3), (-6.8, 0.8, 0.9), (-6.6, 0.62, 1.3)], 0.035, 0.12, 7), "M_Rubber")
    A.add(cyl(0.05, 0.3, 10, bevel=0.008), "M_Steel", (-6.6, 0.62, 1.2))
    lamp_post_head(A, (-6.57, 0, 1.84), 0.07, 0.12)
    A.add(pipe([(-6.25, 0, 0.6), (-4.6, 0, 0.6), (-4.6, 2.2, 0.6), (-3.8, 2.2, 1.2)], 0.07, 0.25, 8), "M_PaintOrange")
    A.add(pipe([(-4.6, 0, 0.6), (-4.6, -2.2, 0.6), (-3.8, -2.2, 1.2)], 0.07, 0.25, 8), "M_PaintOrange")
    handrail(A, [(-5.8, 4.3, 0.44), (5.8, 4.3, 0.44)], 1.0, 0.025, post_every=1.9)
    A.finish(views=[{"dir": (1.0, 0.8, 0.5)}, {"dir": (-1.0, -0.7, 0.45)}, {"dir": (-0.2, 1.0, 0.3)}])


# ------------------------------------------------------------------ tunnel machine
TBM_R = 3.0          # shield radius
TBM_Z = 3.25         # axis height
TBM_FACE = 10.15     # x of the front flange face: the cutterhead centre mounts at (10.55, 0, 3.25)


def add_cutter(A, loc=(0, 0, 0), rot=(0, 0, 0)):
    """Cutterhead built around the X axis (front = +X), centre at the origin."""
    def put(g, mat):
        A.add(g, mat, loc, rot)
    put(ring(3.0, 2.62, 0.8, 40, 0.03).tf(loc=(0, 0, -0.4)).tf(rot=(0, 90, 0)), "M_Steel")
    put(cylx(0.85, 0.9, 24, 0.04), "M_DarkMetal")
    put(cylx(0.5, 1.0, 16, 0.03), "M_PaintOrange")
    for k in range(6):
        a = k * 60.0
        put(box(0.62, 0.72, 1.95, 0.04).tf(loc=(0, 0, 1.75)).tf(rot=(a, 0, 0)), "M_PaintGrey")
        put(box(0.5, 0.3, 1.8, 0.03).tf(loc=(-0.05, 0, 1.75)).tf(rot=(a + 30, 0, 0)), "M_DarkMetal")
        for r in (1.1, 1.6, 2.1, 2.55):
            put(cyly(0.2, 0.09, 14, 0.02).tf(loc=(0.36, 0, r)).tf(rot=(a, 0, 0)), "M_PaintOrange")
            put(box(0.16, 0.3, 0.3, 0.02).tf(loc=(0.3, 0, r)).tf(rot=(a, 0, 0)), "M_DarkMetal")
        put(box(0.1, 1.5, 0.9, 0.02).tf(loc=(0.28, 0, 2.05)).tf(rot=(a + 30, 0, 0)), "M_Steel")
        put(box(0.5, 0.4, 0.16, 0.03).tf(loc=(0.2, 0, 2.98)).tf(rot=(a + 15, 0, 0)), "M_Hazard")
    for k in range(12):
        a = math.radians(k * 30)
        put(cylx(0.045, 0.06, 6).tf(loc=(0.47, 0.66 * math.cos(a), 0.66 * math.sin(a))), "M_Steel")


@asset("Places")
def SM_TunnelCutter(A):
    add_cutter(A)
    A.finish(views=[{"dir": (1.0, 0.5, 0.3)}, {"dir": (-1.0, 0.6, 0.3)}])


@asset("Places")
def SM_TunnelMachine(A):
    # Front flange face at x = TBM_FACE; the cutterhead (SM_TunnelCutter) centre goes at (10.55, 0, 3.25).
    Z = TBM_Z
    A.add(cylx(TBM_R, 9.0, 44, 0.04), "M_PaintWhite", (5.6, 0, Z))
    for x in (1.2, 3.4, 5.6, 7.8, 9.9):
        A.add(ring(TBM_R + 0.06, TBM_R - 0.1, 0.3, 44).tf(loc=(0, 0, -0.15)).tf(rot=(0, 90, 0)), "M_PaintOrange" if x in (1.2, 9.9) else "M_Steel", (x, 0, Z))
    A.add(ring(2.95, 1.1, 0.25, 40, 0.02).tf(loc=(0, 0, -0.125)).tf(rot=(0, 90, 0)), "M_DarkMetal", (TBM_FACE - 0.1, 0, Z))
    A.add(cylx(1.15, 0.5, 28, 0.04), "M_Steel", (TBM_FACE + 0.05, 0, Z))
    bolts(A, (TBM_FACE + 0.03, 0, Z), 2.0, 24, "x", 0.07, 0.08)
    bolts(A, (TBM_FACE + 0.31, 0, Z), 0.9, 12, "x", 0.05, 0.06)
    A.add(ring(2.9, 2.75, 0.5, 40).tf(rot=(0, 90, 0)), "M_DarkMetal", (0.85, 0, Z))
    for k in range(10):
        a = math.radians(18 + k * 36)
        A.add(cylx(0.14, 1.1, 10, 0.01), "M_Steel", (0.7, 2.45 * math.cos(a), Z + 2.45 * math.sin(a)))
    for x in (2.2, 5.6, 9.0):
        A.add(prism([(-0.5, 0.0), (0.5, 0.0), (0.42, 0.75), (-0.42, 0.75)], 4.6, 0.04), "M_DarkMetal", (x, 0, 0))
        for sy in (-1, 1):
            A.add(boxat(x - 0.45, x + 0.45, sy * 2.2 - 0.35, sy * 2.2 + 0.35, 0.6, 1.6, 0.05), "M_PaintGrey")
    for sy in (-1, 1):
        A.add(boxat(3.0, 4.2, sy * 3.0 - 0.06, sy * 3.0 + 0.06, Z - 0.5, Z + 0.5, 0.02), "M_PaintGrey")
        A.add(boxat(6.4, 8.6, sy * 2.98 - 0.05, sy * 2.98 + 0.05, Z - 0.2, Z + 0.2), "M_Hazard")
        A.add(boxat(3.2, 3.3, sy * 3.07 - 0.03, sy * 3.07 + 0.03, Z - 0.15, Z + 0.15), "M_Steel")
    A.add(boxat(4.6, 6.6, -0.5, 0.5, Z + TBM_R - 0.02, Z + TBM_R + 0.12, 0.03), "M_PaintGrey")
    lamp_post_head(A, (5.6, 0, Z + TBM_R + 0.12), 0.1, 0.18)
    # back-up gantry x -10..1: skids, portal frames, deck, conveyor, cabinets, drums, cab
    xs = (-9.8, -7.6, -5.4, -3.2, -1.0, 0.8)
    for sy in (-1, 1):
        A.add(boxat(-10.2, 1.0, sy * 1.9 - 0.2, sy * 1.9 + 0.2, 0.0, 0.3, 0.05), "M_DarkMetal")
        A.add(beam((-10.0, sy * 1.9, 4.3), (0.9, sy * 1.9, 4.3), 0.2), "M_PaintOrange")
        for x in xs:
            A.add(beam((x, sy * 1.9, 0.3), (x, sy * 1.9, 4.3), 0.18), "M_PaintGrey")
        for x in (-8.7, -4.3):
            A.add(rod((x - 1.1, sy * 1.9, 0.4), (x + 1.1, sy * 1.9, 4.2), 0.05), "M_Steel")
        lamp_post_head(A, (-9.8, sy * 1.9, 4.4), 0.08, 0.14)
        A.add(pipe([(0.9, sy * 1.2, 2.0), (1.6, sy * 1.2, 2.0), (1.6, sy * 1.6, 2.6), (1.3, sy * 2.0, Z)], 0.09, 0.3, 8), "M_Rubber")
    for x in xs:
        A.add(beam((x, -1.9, 4.3), (x, 1.9, 4.3), 0.18), "M_PaintGrey")
        A.add(beam((x, -1.9, 1.1), (x, 1.9, 1.1), 0.14), "M_DarkMetal")
    A.add(boxat(-10.0, 0.9, -1.8, 1.8, 1.17, 1.22), "M_TreadPlate")
    handrail(A, [(-10.0, -1.8, 1.22), (-10.0, 1.8, 1.22)], 1.0, 0.025)
    ladder(A, (-10.25, 0.9, 0.0), (-10.05, 0.9, 1.22), (0, 1, 0), 0.5)
    A.add(seg_box((-10.0, 3.2), (1.6, 3.9), 1.0, 0.22, 0.03), "M_PaintGrey")
    A.add(seg_box((-10.0, 3.34), (1.6, 4.04), 0.82, 0.05), "M_Rubber")
    for x in (-9.0, -6.5, -4.0, -1.5):
        A.add(cyly(0.09, 1.1, 10), "M_Steel", (x, 0, 3.2 + (x + 10) * 0.06))
    for i, (x0, x1, m) in enumerate(((-9.4, -7.9, "M_PaintWhite"), (-7.5, -6.2, "M_PaintOrange"), (-3.0, -1.4, "M_PaintWhite"))):
        y0, y1 = (0.5, 1.7) if i % 2 == 0 else (-1.7, -0.5)
        A.add(boxat(x0, x1, y0, y1, 1.22, 2.9, 0.04), m)
        vents(A, x0 + 0.15, x1 - 0.15, y0 if y0 < 0 else y1, 1.6, 9, 0.1, -1 if y0 < 0 else 1)
    for x in (-5.6, -4.4):
        A.add(cyly(0.75, 0.9, 20, 0.03), "M_PaintOrange", (x, -1.05, 2.05))
        A.add(cyly(0.55, 0.8, 18), "M_Rubber", (x, -1.05, 2.05))
        A.add(prism([(-0.5, 0), (0.5, 0), (0.15, 0.85), (-0.15, 0.85)], 1.1, 0.02), "M_DarkMetal", (x, -1.05, 1.22))
    A.add(boxat(-5.9, -3.6, 0.5, 1.7, 1.22, 3.1, 0.06), "M_PaintWhite")
    A.add(boxat(-5.7, -3.8, 1.69, 1.72, 2.0, 2.9), "M_Glass")
    A.add(boxat(-5.92, -5.89, 0.7, 1.5, 2.0, 2.9), "M_Glass")
    A.add(boxat(-5.95, -3.55, 0.45, 1.75, 3.1, 3.2, 0.03), "M_PaintOrange")
    A.finish(views=[{"dir": (1.0, 0.8, 0.4)}, {"dir": (-1.0, -0.8, 0.45)}])


@asset("Places")
def SM_TunnelCrates(A):
    # The machine as landed cargo: cutterhead flat on blocks, shield half-shells, gantry frames, crates, drums.
    for (x, y) in ((-5.6, -1.6), (-5.6, 1.6), (-2.4, -1.6), (-2.4, 1.6)):
        A.add(boxat(x - 0.25, x + 0.25, y - 0.9, y + 0.9, 0.0, 0.45, 0.02), "M_CratePlastic")
    add_cutter(A, (-4.0, 0, 0.92), (0, -90, 0))
    for i, x in enumerate((1.0, 4.6)):
        # half shell: lathe about Z over 180 degrees, then laid down so its axis runs along X and the arch is up
        shell = lathe([(2.86, 0.0), (3.0, 0.0), (3.0, 3.2), (2.86, 3.2)], 26, 0, 180, closed=True)
        A.add(shell.tf(rot=(0, 90, 0)).tf(rot=(90, 0, 0)), "M_PaintWhite", (x, 0, 0.3))
        for dx in (0.3, 2.9):
            b = lathe([(3.0, 0.0), (3.05, 0.0), (3.05, 0.28), (3.0, 0.28)], 26, 0, 180, closed=True)
            A.add(b.tf(rot=(0, 90, 0)).tf(rot=(90, 0, 0)), "M_PaintOrange" if i == 0 else "M_Steel", (x + dx - 0.14, 0, 0.3))
        for sy in (-1, 1):
            A.add(boxat(x - 0.1, x + 3.3, sy * 2.93 - 0.3, sy * 2.93 + 0.3, 0.0, 0.3, 0.03), "M_CratePlastic")
    for k in range(3):
        z = 0.15 + k * 0.32
        for y in (-5.0, -4.2):
            A.add(beam((-6.5, y, z), (0.5, y, z), 0.2), "M_PaintGrey" if k < 2 else "M_PaintOrange")
        for x in (-6.3, -4.0, -1.7, 0.3):
            A.add(beam((x, -5.0, z), (x, -4.2, z), 0.16), "M_DarkMetal")
    for (x0, x1, y0, y1, z0, h, m) in ((-6.6, -4.6, 3.6, 4.9, 0.12, 1.5, "M_CratePlastic"), (-4.3, -2.9, 3.7, 4.8, 0.12, 1.1, "M_PaintGrey"),
                                       (-4.2, -3.0, 3.8, 4.7, 1.22, 0.9, "M_CratePlastic"), (2.0, 4.4, -4.9, -3.6, 0.12, 1.7, "M_PaintWhite"),
                                       (4.7, 6.3, -4.8, -3.7, 0.12, 1.2, "M_CratePlastic")):
        A.add(boxat(x0, x1, y0, y1, z0, z0 + h, 0.05), m)
        A.add(band([(x0 + 0.4, y0 - 0.01, z0), (x0 + 0.4, y0 - 0.01, z0 + h + 0.01), (x0 + 0.4, y1 + 0.01, z0 + h + 0.01), (x0 + 0.4, y1 + 0.01, z0)], 0.08, 0.008, (1, 0, 0)), "M_Strap")
        A.add(boxat(x0 + 0.1, x1 - 0.1, y0 - 0.012, y0, z0 + h * 0.35, z0 + h * 0.6), "M_Hazard")
        if z0 < 1:
            for x in (x0 + 0.2, x1 - 0.2):
                A.add(boxat(x - 0.1, x + 0.1, y0, y1, 0.0, 0.12), "M_DarkMetal")
    for x in (-1.0, 0.9):
        A.add(cyly(0.85, 1.0, 22, 0.03), "M_PaintOrange", (x, 4.2, 0.87))
        A.add(cyly(0.62, 0.86, 20), "M_Rubber", (x, 4.2, 0.87))
        A.add(cyly(0.12, 1.2, 10), "M_Steel", (x, 4.2, 0.87))
        for sx in (-1, 1):
            A.add(boxat(x + sx * 0.75 - 0.2, x + sx * 0.75 + 0.2, 3.75, 4.65, 0.0, 0.28, 0.03), "M_DarkMetal")
    A.finish(views=[{"dir": (1.0, 0.8, 0.6)}, {"dir": (-1.0, -0.8, 0.5)}])


# ------------------------------------------------------------------ cargo ship
@asset("Places")
def SM_CargoShip(A):
    # Squat uncrewed cargo lander, ~13 m across the legs, ~20 m tall, cargo bay and ramp on +X.
    hull = lathe([(0.0, 2.3), (3.3, 2.3), (3.7, 3.1), (3.7, 11.5), (3.45, 14.0), (2.6, 16.8), (1.3, 19.0), (0.5, 19.9), (0.0, 20.0)], 36, closed=False)
    A.add(hull, "M_PaintWhite")
    A.add(lathe([(2.3, 0.9), (2.5, 0.9), (3.45, 2.5), (3.25, 2.5)], 36, closed=True), "M_Scorched")
    A.add(ring(3.76, 3.6, 1.2, 36), "M_Scorched", (0, 0, 3.1))
    for k in range(3):
        a = math.radians(90 + k * 120)
        A.add(lathe([(0.25, 0.9), (0.3, 0.9), (0.75, 0.0), (0.7, 0.0)], 20, closed=True), "M_DarkMetal", (1.35 * math.cos(a), 1.35 * math.sin(a), 1.0))
        A.add(cyl(0.4, 0.5, 14, bevel=0.03), "M_Steel", (1.35 * math.cos(a), 1.35 * math.sin(a), 1.85))
    for z, m in ((5.2, "M_PaintOrange"), (8.6, "M_PaintGrey"), (11.2, "M_PaintOrange")):
        A.add(ring(3.74, 3.6, 0.3, 36), m, (0, 0, z))
    for z in (6.9, 10.0):
        A.add(ring(3.715, 3.5, 0.05, 36), "M_DarkMetal", (0, 0, z))
    for k in range(12):
        a = math.radians(15 + k * 30)
        A.add(beam((3.71 * math.cos(a), 3.71 * math.sin(a), 4.3), (3.71 * math.cos(a), 3.71 * math.sin(a), 11.2), 0.05), "M_PaintGrey")
    for k in range(4):
        a = math.radians(45 + k * 90)
        c, s = math.cos(a), math.sin(a)
        foot = Vector((6.4 * c, 6.4 * s, 0.35))
        A.add(rod((3.6 * c, 3.6 * s, 6.2), foot, 0.2, 10), "M_PaintGrey")
        A.add(rod((3.5 * c, 3.5 * s, 2.9), foot + Vector((0, 0, 0.3)), 0.12, 8), "M_Steel")
        A.add(rod((3.6 * c, 3.6 * s, 6.2), (5.0 * c, 5.0 * s, 3.3), 0.26, 10), "M_PaintOrange")
        for sg in (-1, 1):
            b = a + sg * 0.42
            A.add(rod((3.6 * math.cos(b), 3.6 * math.sin(b), 3.6), foot + Vector((0, 0, 0.5)), 0.07, 6), "M_DarkMetal")
        A.add(cyl(0.95, 0.2, 18, bevel=0.04), "M_DarkMetal", (foot.x, foot.y, 0.0))
        A.add(cyl(0.3, 0.35, 12, bevel=0.03), "M_Steel", (foot.x, foot.y, 0.2))
        A.add(box(0.7, 1.0, 1.0, 0.06).tf(loc=(3.75, 0, 6.2)).tf(rot=(0, 0, math.degrees(a))), "M_PaintGrey")
    # cargo bay on +X: frame, dark interior, open doors, ramp
    A.add(boxat(3.2, 3.95, -1.9, 1.9, 2.75, 7.3, 0.05), "M_PaintGrey")
    A.add(boxat(3.4, 3.97, -1.6, 1.6, 2.95, 7.0), "M_DarkMetal")
    A.add(boxat(3.95, 3.99, -1.6, 1.6, 6.6, 7.0), "M_Hazard")
    for i in range(4):
        A.add(boxat(3.96, 3.985, -1.3 + i * 0.7, -0.9 + i * 0.7, 6.2, 6.4), "M_Lamp")
    for sy in (-1, 1):
        door = box(0.1, 1.6, 4.05, 0.02).tf(loc=(0, sy * 0.8, 0)).tf(rot=(0, 0, sy * 115))
        A.add(door, "M_PaintWhite", (3.95, sy * 1.9, 4.97))
        A.add(seg_box((9.6, 0.12), (3.95, 2.95), 0.1, 0.22, y=sy * 1.55), "M_PaintOrange")
        A.add(rod((3.95, sy * 1.6, 6.4), (7.6, sy * 1.55, 1.2), 0.03), "M_Steel")
    A.add(seg_box((9.6, 0.05), (3.95, 2.88), 3.0, 0.12), "M_TreadPlate")
    A.add(boxat(9.3, 9.75, -1.6, 1.6, 0.0, 0.1), "M_Hazard")
    # robot charging dock beside the ramp
    A.add(boxat(4.3, 5.5, 2.2, 3.4, 0.0, 0.1, 0.02), "M_DarkMetal")
    A.add(boxat(4.4, 4.75, 2.6, 3.0, 0.1, 1.5, 0.03), "M_PaintOrange")
    A.add(boxat(4.75, 4.76, 2.68, 2.92, 1.0, 1.35).fit_uv(), "M_Screen")
    lamp_post_head(A, (4.57, 2.8, 1.5), 0.06, 0.1)
    A.add(pipe([(4.4, 2.8, 0.5), (3.9, 2.6, 0.5), (3.6, 2.2, 2.8)], 0.05, 0.2, 8), "M_Rubber")
    for k in range(4):
        deg = k * 90.0
        A.add(box(0.5, 0.9, 1.3, 0.1).tf(loc=(3.5, 0, 13.0)).tf(rot=(0, 0, deg)), "M_PaintGrey")
        A.add(box(0.04, 1.2, 1.6).tf(loc=(3.72, 0, 9.4)).tf(rot=(0, 0, deg + 45)), "M_Hazard")
    A.add(cyl(0.03, 2.2, 6, r2=0.012), "M_Steel", (0, 0, 19.9))
    lamp_post_head(A, (0.5, 0, 19.75), 0.08, 0.14)
    A.add(ring(1.45, 1.25, 0.2, 24), "M_PaintOrange", (0, 0, 18.6))
    A.finish(views=[{"dir": (1.0, 0.7, 0.3)}, {"dir": (-1.0, -0.8, 0.35)}, {"dir": (1.0, -0.2, 0.12)}])


if __name__ == "__main__":
    run(cli_names())
