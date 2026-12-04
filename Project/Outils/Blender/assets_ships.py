"""MegaJam2026 ships: SM_ShipFallen, SM_ReturnShip."""
import math, os, sys, random
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mjlib import *


# ------------------------------------------------------------------ helpers
def P(r, a, z):
    a = math.radians(a)
    return Vector((r * math.cos(a), r * math.sin(a), z))


def rz(deg):
    return Matrix.Rotation(math.radians(deg), 4, "Z")


def rx(deg):
    return Matrix.Rotation(math.radians(deg), 4, "X")


def ry(deg):
    return Matrix.Rotation(math.radians(deg), 4, "Y")


def T(v):
    return Matrix.Translation(Vector(v))


def polar(r, a, z, extra=None):
    """Matrix placing a local frame at polar position, local +X pointing outward."""
    M = T(P(r, a, z)) @ rz(a)
    return M @ extra if extra is not None else M


def place(A, g, mat, M=None, uvs=1.0):
    if len(g.bm.faces) == 0:
        return
    if g.uv is False:
        g.box_uv()
    if M is not None:
        g.matrix(M)
    A.add(g, mat, uvs=uvs)


def hull_plate(r, t, z0, z1, a0, a1, segs=None, ch=None):
    """Curved raised plate hugging a cylinder of radius r (axis Z)."""
    segs = segs or max(2, int(abs(a1 - a0) / 7.5))
    ch = t if ch is None else ch
    return lathe([(r - 0.03, z0), (r, z0), (r + t, z0 + ch), (r + t, z1 - ch), (r, z1), (r - 0.03, z1)], segs, a0, a1, closed=True)


def ogive(r, z0, L, n=8, p=2.0, q=0.7):
    return [(r * (1 - (i / n) ** p) ** q, z0 + L * i / n) for i in range(1, n)]


def bell(s=1.0, segs=20):
    """Engine: chamber at z=0, nozzle exit at z=-1.15*s. Returns (bell, rings)."""
    pr = [(0, 0), (0.30, 0), (0.34, -0.05), (0.34, -0.2), (0.2, -0.38), (0.30, -0.55), (0.42, -0.75), (0.52, -0.95), (0.6, -1.15),
          (0.57, -1.15), (0.49, -0.95), (0.39, -0.75), (0.27, -0.55), (0.16, -0.40), (0, -0.40)]
    b = lathe([(r * s, z * s) for r, z in pr], segs, closed=False)
    rg = Geo()
    for (r, z) in ((0.33, -0.60), (0.455, -0.82), (0.565, -1.06)):
        rg.join(torus(r * s + 0.01, 0.022 * s, segs, 6).tf(loc=(0, 0, z * s)))
    # turbopump clutter on the chamber
    rg.join(cyl(0.09 * s, 0.3 * s, 8).tf(loc=(0.36 * s, 0, -0.28 * s)))
    rg.join(pipe([(0.36 * s, 0, -0.28 * s), (0.5 * s, 0, -0.4 * s), (0.42 * s, 0.2 * s, -0.62 * s)], 0.03 * s, 0.08 * s, 6))
    return b, rg


def foot_pad(R=0.7):
    return lathe([(0, 0), (R * 0.88, 0), (R, 0.06), (R, 0.11), (R * 0.4, 0.24), (R * 0.4, 0.34), (0, 0.34)], 16, closed=False)


def porthole(r=0.2):
    """Axis +X local: frame ring + glass, sitting on x=0 plane."""
    fr = ring(r + 0.06, r, 0.07, 16, bevel=0.015).tf(rot=(0, 90, 0))
    gl = cyl(r + 0.005, 0.02, 16).tf(loc=(0.02, 0, 0), rot=(0, 90, 0))
    return fr, gl


def rcs_pod():
    """Local +X outward. Returns (body, nozzles)."""
    body = prism([(-0.05, -0.35), (0.22, -0.25), (0.28, 0.0), (0.22, 0.25), (-0.05, 0.35)], 0.5, 0.03)
    nz = Geo()
    for (loc, rot) in (((0.27, 0, 0), (0, 90, 0)), ((0.12, 0.25, 0), (-90, 0, 0)), ((0.12, -0.25, 0), (90, 0, 0)), ((0.14, 0, 0.3), (0, 20, 0))):
        nz.join(lathe([(0.03, 0), (0.075, 0.12), (0.06, 0.12), (0.02, 0.02)], 10, closed=True).tf(loc=loc, rot=rot))
    return body, nz


def wheel(R=0.28, W=0.18, lugs=14, segs=16):
    """Axis Z, centred. Returns (tyre, hub)."""
    hw = W / 2; b = W * 0.22
    circ = max(0.5, round(2 * math.pi * R / 0.5) * 0.5)
    tyre = lathe([(R * 0.62, -hw), (R - b, -hw), (R, -hw + b), (R, hw - b), (R - b, hw), (R * 0.62, hw)], segs, closed=True, u_repeat=circ)
    for i in range(lugs):
        a = 360.0 * i / lugs
        lg = box(0.035, 2 * math.pi * R / lugs * 0.5, W * 0.46).tf(rot=(25 if i % 2 else -25, 0, 0))
        lg.tf(loc=P(R + 0.008, a, (W * 0.24) * (1 if i % 2 else -1)), rot=(0, 0, a))
        tyre.join(lg)
    hub = lathe([(0, -hw * 0.7), (R * 0.64, -hw * 0.7), (R * 0.64, hw * 0.7), (R * 0.5, hw * 0.75), (R * 0.42, hw * 0.45), (R * 0.2, hw * 0.45),
                 (R * 0.16, hw * 0.9), (0, hw * 0.9)], segs, closed=False)
    return tyre, hub


# ------------------------------------------------------------------ SM_ReturnShip
@asset("Places")
def SM_ReturnShip(A):
    R = 2.5
    rnd = random.Random(7)
    hull = [(0, 1.5), (2.15, 1.5), (2.15, 0.9), (2.38, 0.9), (2.5, 1.4), (2.5, 5.0), (2.5, 9.0), (2.5, 13.0), (2.5, 17.0)] + ogive(R, 17.0, 7.0, 10) + [(0, 24.0)]
    A.add(lathe(hull, 48, closed=False), "M_PaintWhite", uvs=0.4)
    # nose heat cap
    og = ogive(R, 17.0, 7.0, 10)
    A.add(lathe([(0, og[-3][1])] + [(r + 0.025, z) for r, z in og[-3:]] + [(0.12, 24.03), (0.12, 24.35), (0.05, 24.4), (0, 24.4)], 24, closed=False), "M_Scorched")
    # belts
    for z, h, t, m in ((1.42, 0.22, 0.05, "M_DarkMetal"), (5.75, 0.55, 0.03, "M_PaintOrange"), (6.3, 0.1, 0.05, "M_DarkMetal"),
                       (11.2, 0.14, 0.05, "M_DarkMetal"), (16.75, 0.3, 0.05, "M_DarkMetal"), (16.3, 0.4, 0.025, "M_PaintGrey")):
        A.add(lathe([(R - 0.03, z), (R, z), (R + t, z + 0.03), (R + t, z + h - 0.03), (R, z + h), (R - 0.03, z + h)], 48, closed=True), m)
    A.add(lathe([(2.12, 0.88), (2.40, 0.88), (2.42, 0.96), (2.40, 1.04), (2.12, 1.04)], 48, closed=True), "M_Scorched")
    # raised hull panels
    for i in range(22):
        z0 = rnd.choice([2.0, 6.6, 7.6, 8.8, 9.8, 11.6, 12.6, 13.8, 15.0])
        a0 = rnd.uniform(25, 330)
        if 60 < a0 < 110 and z0 < 3:
            continue
        w = rnd.uniform(14, 30); h = rnd.uniform(0.7, 1.5)
        A.add(hull_plate(R, 0.02, z0, z0 + h, a0, a0 + w), rnd.choice(["M_PaintGrey", "M_PaintWhite", "M_PaintWhite"]))
    # cable raceways + pipes
    for a in (135, 315):
        place(A, box(0.14, 0.34, 14.6, 0.03), "M_PaintGrey", polar(R + 0.05, a, 9.3))
        for z in (3.0, 6.9, 10.2, 13.5, 16.0):
            place(A, box(0.18, 0.44, 0.12, 0.02), "M_DarkMetal", polar(R + 0.05, a, z))
    for da in (-2.2, 2.2):
        A.add(sweep([P(R + 0.07, 104 + da, 1.5), P(R + 0.07, 104 + da, 9.5), P(R - 0.05, 104 + da, 9.7)], r=0.045, segs=8), "M_Steel")
    for z in (2.2, 4.0, 6.0, 8.0, 9.3):
        place(A, box(0.1, 0.28, 0.06, 0.01), "M_DarkMetal", polar(R + 0.04, 104, z))
    # windows: crew deck + cockpit
    for (a, z, r) in ((-28, 7.3, 0.22), (28, 7.3, 0.22), (-34, 14.6, 0.26), (0, 14.9, 0.3), (34, 14.6, 0.26), (180, 7.3, 0.22), (90, 14.6, 0.24), (270, 14.6, 0.24)):
        fr, gl = porthole(r)
        place(A, fr, "M_DarkMetal", polar(R - 0.01, a, z))
        place(A, gl, "M_Glass", polar(R - 0.01, a, z))
    # RCS pods
    for a in (0, 90, 180, 270):
        b, n = rcs_pod()
        place(A, b, "M_PaintGrey", polar(R, a + 45, 16.0)); place(A, n, "M_Scorched", polar(R, a + 45, 16.0))
    for a in (90, 270):
        b, n = rcs_pod()
        place(A, b, "M_PaintGrey", polar(R, a - 20, 3.6)); place(A, n, "M_Scorched", polar(R, a - 20, 3.6))
    # antenna dish: SM_ShipDish (same frame), it falls off at lift-off. Whip antennas on the nose:
    A.add(cyl(0.02, 2.2, 6, r2=0.008), "M_DarkMetal", P(1.9, 160, 18.6))
    A.add(cyl(0.02, 1.6, 6, r2=0.008), "M_DarkMetal", P(1.9, 200, 18.6))
    # ---- engines
    b, rg = bell(1.0, 24)
    A.add(b, "M_Steel", (0, 0, 1.5)); A.add(rg, "M_DarkMetal", (0, 0, 1.5))
    for a in (0, 90, 180, 270):
        b, rg = bell(0.9, 20)
        place(A, b, "M_Steel", T(P(1.32, a, 1.5)) @ rz(a + 50)); place(A, rg, "M_DarkMetal", T(P(1.32, a, 1.5)) @ rz(a + 50))
    for a in (45, 135, 225, 315):
        A.add(box(0.5, 0.5, 0.35, 0.05), "M_DarkMetal", P(1.5, a, 1.35), (0, 0, a))
    # ---- landing legs: SM_ShipLeg, with their hinge fairings and strut mounts, placed by the game on the
    # four diagonals at LEG_HINGE. At lift-off they all stay on the ground, so the hull leaves clean.
    # ---- crew hatch (+X), sill z=3.0
    A.add(hull_plate(R, 0.035, 2.86, 5.1, -15.5, 15.5), "M_DarkMetal")
    A.add(hull_plate(R + 0.03, 0.05, 3.0, 4.95, -12, 12, ch=0.03), "M_PaintGrey")
    fr, gl = porthole(0.14)
    A.add(fr, "M_Steel", (R + 0.07, 0, 4.35)); A.add(gl, "M_Glass", (R + 0.07, 0, 4.35))
    A.add(pipe([(R + 0.08, -0.3, 3.75), (R + 0.17, -0.3, 3.75), (R + 0.17, -0.3, 4.15), (R + 0.08, -0.3, 4.15)], 0.02, 0.05), "M_Steel", uvs=2)
    A.add(ring(0.14, 0.11, 0.03, 12).tf(rot=(0, 90, 0)), "M_PaintOrange", (R + 0.09, 0.0, 3.75))
    A.add(box(0.03, 0.26, 0.04, 0.01), "M_PaintOrange", (R + 0.11, 0.0, 3.75))
    for z in (3.3, 4.6):
        A.add(box(0.07, 0.1, 0.22, 0.015), "M_Steel", (R + 0.03, 0.53, z))
    # the lamp over the hatch is SM_ShipLamp (same frame): it falls off at lift-off
    # the porch at the hatch is SM_ShipPorch (same frame): it falls off at lift-off
    # the stairs down to the ground are SM_ShipStair (same frame): they stay on the ground at lift-off
    # ---- fuel port (+Y) at z=1.2
    A.add(hull_plate(2.47, 0.05, 0.93, 1.5, 76, 104, ch=0.03), "M_PaintOrange")
    A.add(cyl(0.16, 0.14, 16, bevel=0.02), "M_DarkMetal", (0, 2.5, 1.2), (-90, 0, 0), uvs=2)
    A.add(ring(0.12, 0.085, 0.08, 16, bevel=0.01), "M_Steel", (0, 2.63, 1.2), (-90, 0, 0), uvs=2)
    A.add(cyl(0.085, 0.03, 12), "M_Scorched", (0, 2.63, 1.2), (-90, 0, 0))
    for i in range(6):
        A.add(cyl(0.014, 0.03, 6), "M_Steel", (0.135 * math.cos(i * 1.047), 2.63, 1.2 + 0.135 * math.sin(i * 1.047)), (-90, 0, 0))
    for sx in (-1, 1):
        A.add(box(0.14, 0.02, 0.4, 0.004), "M_Hazard", (sx * 0.33, 2.515, 1.2), (0, 0, -sx * 7.5))
    A.add(pipe([(-0.48, 2.5, 1.02), (-0.48, 2.58, 1.02), (-0.48, 2.58, 1.38), (-0.48, 2.5, 1.38)], 0.016, 0.04), "M_Steel", uvs=2)
    A.finish(views=[{"dir": (1.0, 0.85, 0.3)},
                    {"pos": (9.5, 6.5, 3.2), "target": (3.2, 0.3, 2.4), "lens": 30},
                    {"pos": (2.2, 7.0, 1.7), "target": (0.3, 2.4, 1.3), "lens": 35},
                    {"pos": (-9, -14, 20), "target": (0, 0, 18), "lens": 40}])


# ------------------------------------------------------------------ SM_ShipLeg
LEG_HINGE = (2.45, 5.3)      # (radius, height) of the leg's hinge on the return ship, used by the game too


@asset("Places")
def SM_ShipLeg(A):
    """One landing leg of the return ship, drawn for the diagonal at angle 0, with its hinge at the origin.
    Outward = +X, down = -Z. The game places four, one per diagonal; at lift-off they stay and fall over."""
    R = 2.5
    H = Vector((LEG_HINGE[0], 0.0, LEG_HINGE[1]))

    def L(r, a, z):
        return P(r, a, z) - H
    top = L(R - 0.05, 0, 5.3); foot = L(5.35, 0, 0.34)
    mid = top.lerp(foot, 0.58); mid2 = top.lerp(foot, 0.5)
    A.add(sweep([top, mid], r=0.19, segs=12), "M_PaintWhite", uvs=0.5)
    A.add(sweep([mid2, mid.lerp(foot, 0.12)], r=0.225, segs=12), "M_DarkMetal")
    A.add(sweep([mid, foot], r=0.12, segs=12), "M_Steel")
    for da in (-24, 24):   # side struts, from their mounts on the hull to the foot
        A.add(sweep([L(R - 0.06, da, 1.85), L(5.1, da * 0.04, 0.42)], r=0.075, segs=8), "M_DarkMetal")
    A.add(sweep([L(R - 0.05, 0, 2.6), top.lerp(foot, 0.45)], r=0.06, segs=8), "M_Steel")
    A.add(foot_pad(0.72), "M_DarkMetal", L(5.35, 0, 0.0))
    A.add(cyl(0.2, 0.26, 12, bevel=0.03), "M_Steel", L(5.35, 0, 0.26))
    # hinge fairing and strut mounts: they held the leg on the hull, and they leave with it
    toH = T(-H)
    place(A, box(0.75, 0.7, 1.5, 0.08).tf(rot=(0, 28, 0)), "M_PaintGrey", toH @ polar(R + 0.12, 0, 5.15))
    place(A, box(0.5, 0.9, 0.2, 0.04), "M_PaintOrange", toH @ polar(R + 0.05, 0, 4.3))
    for da in (-24, 24):
        place(A, box(0.3, 0.3, 0.3, 0.04), "M_PaintGrey", toH @ polar(R + 0.02, da, 1.85))
    A.finish(views=[{"dir": (0.2, 1.0, 0.3)}])


# ------------------------------------------------------------------ SM_ShipDish, SM_ShipLamp
@asset("Places")
def SM_ShipDish(A):
    """The antenna dish bolted to the return ship's side, with its two arms, in the ship's frame
    (origin = ship origin). Not part of the ship that flies: it falls off at lift-off."""
    R = 2.5
    dM = polar(R + 0.55, 205, 12.3, ry(60))
    place(A, lathe([(0, 0), (0.25, 0.03), (0.5, 0.12), (0.62, 0.22), (0.6, 0.24), (0.48, 0.15), (0.24, 0.07), (0, 0.05)], 18, closed=False), "M_PaintWhite", dM)
    place(A, cyl(0.015, 0.4, 6).tf(loc=(0, 0, 0.05)), "M_Steel", dM)
    place(A, cyl(0.04, 0.05, 8).tf(loc=(0, 0, 0.43)), "M_DarkMetal", dM)
    A.add(pipe([P(R - 0.05, 205, 11.9), P(R + 0.35, 205, 11.9), P(R + 0.55, 205, 12.3)], 0.04, 0.1), "M_DarkMetal")
    A.add(pipe([P(R - 0.05, 205, 12.7), P(R + 0.3, 205, 12.6), P(R + 0.55, 205, 12.3)], 0.025, 0.1), "M_DarkMetal")
    A.finish(views=[{"dir": (-0.8, -0.5, 0.3)}])


@asset("Places")
def SM_ShipLamp(A):
    """The work lamp over the return ship's hatch, with its hood, in the ship's frame (origin = ship origin).
    It falls off at lift-off."""
    R = 2.5
    A.add(box(0.12, 0.6, 0.1, 0.02), "M_Lamp", (R + 0.02, 0, 5.22))
    A.add(box(0.2, 0.75, 0.05, 0.015), "M_DarkMetal", (R + 0.04, 0, 5.3))
    A.finish(views=[{"dir": (1.0, 0.3, 0.3)}])


# ------------------------------------------------------------------ SM_ShipPorch
@asset("Places")
def SM_ShipPorch(A):
    """The porch at the return ship's hatch (platform, rails, its two struts), in the ship's frame
    (origin = ship origin). The game places it with the ship; at lift-off it falls off and rolls away."""
    A.add(box(1.34, 1.5, 0.07, 0.01), "M_TreadPlate", (3.1, 0, 2.965))
    A.add(box(1.34, 1.5, 0.12, 0.02), "M_DarkMetal", (3.1, 0, 2.87))
    A.add(box(0.04, 1.5, 0.06), "M_Hazard", (3.76, 0, 2.97))
    for sy in (-1, 1):
        A.add(sweep([(3.6, sy * 0.6, 2.82), (2.42, sy * 0.6, 1.75)], r=0.05, segs=8), "M_DarkMetal")
        A.add(pipe([(2.5, sy * 0.72, 3.0), (2.56, sy * 0.72, 4.02), (3.72, sy * 0.72, 4.02), (3.72, sy * 0.72, 3.0)], 0.028, 0.08), "M_PaintOrange", uvs=2)
        A.add(sweep([(2.56, sy * 0.72, 3.5), (3.72, sy * 0.72, 3.5)], r=0.02, segs=6), "M_Steel")
        A.add(sweep([(3.15, sy * 0.72, 3.0), (3.15, sy * 0.72, 4.02)], r=0.02, segs=6), "M_Steel")
    A.finish(views=[{"dir": (1.0, 0.6, 0.4)}])


# ------------------------------------------------------------------ SM_ShipStair
@asset("Places")
def SM_ShipStair(A):
    """The return ship's stairs from the porch down to the ground, in the ship's own frame (origin = ship origin).
    The game places it with the ship; at lift-off it stays on the ground, shaken by the blast."""
    # stairs down +X: 15 risers of 0.2 m
    run = 0.29
    x0 = 3.77
    for i in range(1, 15):
        A.add(box(0.30, 1.12, 0.04, 0.008), "M_TreadPlate", (x0 + run * (i - 0.5), 0, 3.0 - 0.2 * i - 0.02))
    xe = x0 + run * 14.5
    for sy in (-1, 1):
        A.add(sweep([(x0 - 0.02, sy * 0.59, 2.86), (xe + 0.12, sy * 0.59, 0.0)], profile=rect_profile(0.05, 0.22), up=(0, 1, 0)), "M_DarkMetal")
        rail = [(x0, sy * 0.6, 4.02), (xe, sy * 0.6, 1.02), (xe + 0.12, sy * 0.6, 0.9), (xe + 0.12, sy * 0.6, 0.02)]
        A.add(pipe([(3.72, sy * 0.72, 4.02)] + rail, 0.028, 0.1), "M_PaintOrange", uvs=2)
        for i in (3, 7, 11):
            x = x0 + run * i; z = 3.0 - 0.2 * i - 0.07
            A.add(sweep([(x, sy * 0.6, z), (x, sy * 0.6, z + 1.08)], r=0.02, segs=6), "M_Steel")
        A.add(box(0.35, 0.2, 0.04, 0.01), "M_DarkMetal", (xe + 0.1, sy * 0.59, 0.02))
    # stair mid support
    A.add(pipe([(5.9, -0.59, 1.35), (5.9, -0.59, 0.03)], 0.035), "M_DarkMetal")
    A.add(pipe([(5.9, 0.59, 1.35), (5.9, 0.59, 0.03)], 0.035), "M_DarkMetal")
    A.add(sweep([(5.9, -0.59, 0.7), (5.9, 0.59, 0.7)], r=0.025, segs=6), "M_DarkMetal")
    for sy in (-1, 1):
        A.add(cyl(0.12, 0.03, 10), "M_DarkMetal", (5.9, sy * 0.59, 0))
    A.finish(views=[{"dir": (0.3, 1.0, 0.35)}])


# ------------------------------------------------------------------ SM_ShipFallen
@asset("Places")
def SM_ShipFallen(A):
    R = 2.5; RI = 2.38
    rnd = random.Random(11)
    AX = 2.35                       # hull axis height (sinks: flattened belly at z = -0.07)
    BASE = T((-9.0, 0, AX)) @ ry(90)      # ship frame (axis +Z, 0..18) -> world (axis +X); ship +X = down
    piv = Vector((1.75, 0, AX))
    FORE = T(piv + Vector((0.25, -0.12, 0))) @ rz(-8.5) @ rx(14) @ T(-piv) @ BASE

    def S(g, mat, uvs=1.0, M=BASE):
        place(A, g, mat, M, uvs)

    def F(g, mat, uvs=1.0):
        place(A, g, mat, FORE, uvs)

    def jag(a):
        return math.sin(3 * a + 1.3) * 0.5 + math.sin(7 * a + 0.4) * 0.3 + math.sin(13 * a + 2.1) * 0.25 + math.sin(23 * a) * 0.12

    def crumpler(zb, sign, dents, flat=True):
        def fn(v):
            x, y, z = v
            a = math.atan2(y, x); r = math.hypot(x, y)
            if r < 0.3:
                return v
            outer = r > (R + RI) / 2 - 0.0 if r > 2.0 else True
            d = (zb - z) * sign
            if d < 0.9:
                k = 1 - max(d, 0) / 0.9
                z = z + sign * (jag(a) * 0.42 - 0.1) * k * k
                r = r * (1 + 0.07 * k * jag(a * 1.7 + 1.0))
            for (ac, zc, dep, sa, sz) in dents:
                da = (a - math.radians(ac) + math.pi) % (2 * math.pi) - math.pi
                r -= dep * math.exp(-(da * da) / (sa * sa) - ((z - zc) ** 2) / (sz * sz))
            x = r * math.cos(a); y = r * math.sin(a)
            if flat:
                x = min(x, 2.42 if outer else 2.31)
            return (x, y, z)
        return fn

    # ---- aft shell (z 1.0 .. 10.4), cargo bay cut on +Y
    zs = [1.0, 1.6, 2.2, 2.8, 3.4, 4.0, 4.6, 5.2, 5.8, 6.4, 7.0, 7.6, 8.2, 8.8, 9.3, 9.7, 10.0, 10.2, 10.4]
    aft = lathe([(R, z) for z in zs] + [(RI, z) for z in reversed(zs)], 48, closed=True)
    aft.deform(crumpler(10.4, 1, [(180, 9.7, 0.55, 0.45, 0.9), (262, 6.2, 0.28, 0.35, 1.3), (150, 2.6, 0.2, 0.3, 0.8), (225, 9.9, 0.3, 0.3, 0.6)]))
    cutter = box(2.8, 2.2, 4.0).tf(loc=(0, 2.5, 6.5))
    aft = boolean(aft, cutter)
    S(aft, "M_PaintWhite", 0.4)
    # ---- fore shell (z 10.6 .. 18)
    zf = [10.6, 10.8, 11.0, 11.3, 11.8, 12.4, 13.0, 13.5, 14.0]
    og = ogive(R, 14.0, 4.0, 9)
    ogi = [(r - 0.12, z) for r, z in og if r - 0.12 > 0.2]
    fore = lathe([(R, z) for z in zf] + og + [(0, 18.0), (0, 17.75)] + list(reversed(ogi)) + [(RI, z) for z in reversed(zf)], 48, closed=True)
    fore.deform(crumpler(10.6, -1, [(170, 11.1, 0.5, 0.5, 0.8), (25, 16.4, 0.55, 0.7, 1.0), (300, 13.0, 0.22, 0.3, 0.9), (95, 10.9, 0.3, 0.25, 0.5)]))
    F(fore, "M_PaintWhite", 0.4)
    cap = lathe([(0, og[-3][1])] + [(r + 0.03, z) for r, z in og[-3:]] + [(0, 18.04)], 24, closed=False)
    cap.deform(crumpler(0, -1, [(25, 16.4, 0.5, 0.7, 1.0)], flat=False))
    F(cap, "M_Scorched")

    # ---- internal structure: bulkheads, ring frames, stringers
    S(cyl(2.36, 0.12, 32).tf(loc=(0, 0, 9.0)), "M_DarkMetal")
    S(cyl(2.36, 0.2, 32).tf(loc=(0, 0, 1.25)), "M_DarkMetal")
    F(cyl(2.36, 0.12, 32).tf(loc=(0, 0, 11.9)), "M_DarkMetal")
    for z, fr in ((9.45, False), (9.9, False), (11.2, True), (11.55, True)):
        g = ring(2.33, 2.12, 0.08, 32)
        g.tf(loc=(0, 0, z))
        (F if fr else S)(g, "M_Steel")
    for i in range(16):
        a = i * 22.5 + 6
        L = rnd.uniform(1.0, 2.1)
        g = box(0.16, 0.07, L, 0.01).tf(loc=P(2.25, a, 9.1 + L / 2), rot=(0, rnd.uniform(-10, 14), a))
        S(g, "M_Steel")
        if i % 2 == 0:
            L2 = rnd.uniform(0.6, 1.5)
            g = box(0.16, 0.07, L2, 0.01).tf(loc=P(2.25, a + 9, 11.9 - L2 / 2), rot=(0, rnd.uniform(-12, 12), a + 9))
            F(g, "M_Steel")
    # bulkhead face detail (aft, facing the break)
    for a in (0, 60, 120):
        S(box(4.5, 0.1, 0.1, 0.02).tf(loc=(0, 0, 9.16), rot=(0, 0, a)), "M_Steel")
    S(cyl(0.55, 0.12, 16, bevel=0.03).tf(loc=(0, 0, 9.12)), "M_PaintGrey")
    S(torus(0.3, 0.03, 12, 6).tf(loc=(0, 0, 9.27)), "M_PaintOrange")
    for a in (30, 150, 270):
        S(cyl(0.38, 0.5, 14, bevel=0.06).tf(loc=P(1.45, a, 9.1)), "M_Foil")
    for a in (90, 210):
        F(cyl(0.42, 0.5, 14, bevel=0.06).tf(loc=P(1.3, a, 11.4)), "M_Foil")
    F(box(4.5, 0.1, 0.1, 0.02).tf(loc=(0, 0, 11.86), rot=(0, 0, 40)), "M_Steel")
    F(box(4.5, 0.1, 0.1, 0.02).tf(loc=(0, 0, 11.86), rot=(0, 0, 130)), "M_Steel")
    # dangling cables across / out of the break (world space)
    def W(p, M=BASE):
        return M @ Vector(p)
    for i in range(7):
        a = rnd.uniform(100, 260)
        p0 = W(P(2.1, a, 9.2)); p1 = W(P(rnd.uniform(1.0, 2.0), a + rnd.uniform(-20, 20), 10.0 + rnd.uniform(0, 0.5)))
        end = Vector((p1.x + rnd.uniform(0.1, 0.5), p1.y + rnd.uniform(-0.4, 0.4), max(0.03, p1.z - rnd.uniform(1.2, 3.5))))
        if end.z < 0.1:
            pts = [p0, p1, Vector((end.x, end.y, 0.35)), Vector((end.x + 0.3, end.y + 0.2, 0.04)), Vector((end.x + 0.8, end.y - 0.1, 0.04))]
        else:
            pts = [p0, p1, end]
        A.add(sweep(fillet(pts, 0.4, 4), r=rnd.choice([0.025, 0.035, 0.045]), segs=6), rnd.choice(["M_Rubber", "M_Rubber", "M_PaintOrange"]))

    # ---- cargo bay recess (ship z 4.5..8.5, +Y side)
    S(box(2.96, 0.08, 4.16).tf(loc=(0, 0.2, 6.5)), "M_PaintGrey")
    for sx in (-1, 1):
        S(box(0.08, 2.0, 4.16).tf(loc=(sx * 1.44, 1.2, 6.5)), "M_TreadPlate" if sx > 0 else "M_PaintGrey")
    for z in (4.46, 8.54):
        S(box(2.96, 2.0, 0.08).tf(loc=(0, 1.2, z)), "M_PaintGrey")
    for z in (5.3, 6.5, 7.7):       # frames on the back wall
        S(box(2.8, 0.12, 0.1, 0.02).tf(loc=(0, 0.3, z)), "M_DarkMetal")
        S(box(0.1, 1.7, 0.1, 0.02).tf(loc=(-1.36, 1.15, z)), "M_DarkMetal")
    for x in (-0.7, 0.4):
        S(box(0.06, 0.06, 3.9, 0.01).tf(loc=(x, 0.29, 6.5)), "M_Steel")
    S(box(0.08, 0.5, 0.12, 0.02).tf(loc=(-1.36, 1.0, 5.9)), "M_Lamp")
    S(box(0.08, 0.5, 0.12, 0.02).tf(loc=(-1.36, 1.0, 7.1)), "M_Lamp")
    # opening frame
    for z in (4.47, 8.53):
        S(hull_plate(R, 0.05, z - 0.07, z + 0.07, 55, 125, ch=0.02), "M_DarkMetal")
    for a in (55.5, 124.5):
        S(hull_plate(R, 0.05, 4.4, 8.6, a - 1.6, a + 1.6, ch=0.02), "M_DarkMetal")
    S(box(0.05, 0.1, 4.0).tf(loc=(1.40, 2.05, 6.5)), "M_Hazard")
    # tumbled cargo on the lower wall (ship +X = down)
    crates = [((0.9, 0.9, 0.8), (1.0, 1.05, 5.2), 8, "M_CratePlastic"), ((0.7, 0.8, 1.1), (1.05, 1.0, 6.3), -14, "M_CratePlastic"),
              ((0.6, 0.6, 0.6), (0.38, 0.95, 5.3), 25, "M_PaintOrange"), ((0.8, 1.0, 0.9), (1.0, 0.95, 7.7), 5, "M_CratePlastic"),
              ((0.5, 0.7, 0.6), (1.15, 1.75, 7.0), 40, "M_PaintGrey")]
    for (sz, loc, rot, m) in crates:
        S(box(sz[0], sz[1], sz[2], 0.04).tf(loc=loc, rot=(rot, 0, rot * 0.5)), m)
        S(box(sz[0] + 0.02, 0.08, sz[2] + 0.02, 0.01).tf(loc=loc, rot=(rot, 0, rot * 0.5)), "M_Strap")
    for z in (5.75, 7.05):
        S(cyl(0.2, 0.9, 12, bevel=0.03).tf(loc=(1.2, 0.75, z), rot=(90, 0, 20)), "M_PaintWhite")
    # crate spilled out of the bay onto the ground
    A.add(box(0.8, 0.7, 0.6, 0.04), "M_CratePlastic", (-3.2, 3.9, 0.3), (0, 0, 24))
    A.add(box(0.82, 0.08, 0.62, 0.01), "M_Strap", (-3.2, 3.9, 0.3), (0, 0, 24))
    A.add(cyl(0.2, 0.9, 12, bevel=0.03), "M_PaintOrange", (-1.6, 3.6, 0.2), (90, 0, 65))

    # ---- cargo door, hinged along its upper edge, swung open
    hp = P(R, 123, 0)
    HING = T(hp) @ rz(108) @ T(-hp)
    DOOR = BASE @ HING
    door = lathe([(R - 0.07, 4.56), (R + 0.03, 4.56), (R + 0.03, 8.44), (R - 0.07, 8.44)], 9, 57, 123, closed=True)
    S(door, "M_PaintWhite", 0.4, M=DOOR)
    for z in (4.8, 5.7, 6.5, 7.3, 8.2):
        S(lathe([(R - 0.16, z - 0.05), (R - 0.06, z - 0.05), (R - 0.06, z + 0.05), (R - 0.16, z + 0.05)], 9, 59, 121, closed=True), "M_DarkMetal", M=DOOR)
    for a in (62, 90, 118):
        S(lathe([(R - 0.15, 4.7), (R - 0.06, 4.7), (R - 0.06, 8.3), (R - 0.15, 8.3)], 1, a - 1.5, a + 1.5, closed=True), "M_DarkMetal", M=DOOR)
    S(hull_plate(R + 0.03, 0.02, 5.2, 7.8, 70, 110), "M_PaintGrey", M=DOOR)
    S(hull_plate(R + 0.03, 0.025, 4.6, 4.9, 60, 120), "M_Hazard", M=DOOR)
    for z in (4.75, 6.5, 8.25):     # hinges
        S(cyl(0.09, 0.35, 10, bevel=0.01).tf(loc=P(R + 0.04, 123, z - 0.175)), "M_Steel")
    for z in (4.62, 8.38):          # gas struts
        p0 = W(P(RI - 0.05, 100, z)); p1 = DOOR @ P(R - 0.12, 80, z)
        mid = p0.lerp(p1, 0.55)
        A.add(sweep([p0, mid], r=0.05, segs=8), "M_DarkMetal")
        A.add(sweep([mid, p1], r=0.03, segs=8), "M_Steel")

    # ---- exterior: belts, plates, raceway, windows, hatch, RCS
    for z, h, t, m in ((1.0, 0.25, 0.05, "M_DarkMetal"), (3.7, 0.5, 0.03, "M_PaintOrange")):
        g = lathe([(R - 0.03, z), (R, z), (R + t, z + 0.03), (R + t, z + h - 0.03), (R, z + h), (R - 0.03, z + h)], 48, closed=True)
        g.deform(crumpler(99, 1, [(150, 2.6, 0.2, 0.3, 0.8)]))
        S(g, m)
    g = lathe([(R - 0.03, 13.6), (R, 13.6), (R + 0.03, 13.63), (R + 0.03, 13.97), (R, 14.0), (R - 0.03, 14.0)], 48, closed=True)
    g.deform(crumpler(0, -1, [(300, 13.0, 0.22, 0.3, 0.9)]))
    F(g, "M_PaintOrange")
    for i in range(16):             # raised panels (upper half / sides so they stay visible)
        a0 = rnd.uniform(100, 290); w = rnd.uniform(12, 26)
        z0 = rnd.choice([1.5, 2.6, 4.4, 5.6, 6.8, 7.9]); h = rnd.uniform(0.6, 1.1)
        if a0 < 130 and 4.2 < z0 + h and z0 < 8.7:
            continue
        if 240 < a0 + w / 2 < 285 and 4.5 < z0 < 8:
            continue
        S(hull_plate(R, 0.02, z0, z0 + h, a0, a0 + w), rnd.choice(["M_PaintGrey", "M_PaintWhite"]))
    for i in range(6):
        a0 = rnd.uniform(60, 280); z0 = rnd.choice([12.3, 13.0, 12.6])
        if abs((a0 + 10) - 170) < 40 or abs(a0 - 300) < 30:
            continue
        F(hull_plate(R, 0.02, z0, z0 + rnd.uniform(0.5, 0.9), a0, a0 + rnd.uniform(12, 22)), rnd.choice(["M_PaintGrey", "M_PaintWhite"]))
    # scorch / exposed patches
    for (a0, a1, z0, z1) in ((135, 160, 4.6, 6.0), (300, 330, 2.0, 3.4), (200, 222, 7.8, 8.7)):
        S(hull_plate(R, 0.015, z0, z1, a0, a1), "M_Scorched")
    # peeled / torn plates near the break
    for (a0, w, z0, h, tilt, fr) in ((118, 26, 9.2, 1.3, 38, False), (228, 22, 9.0, 1.2, -30, False), (285, 24, 9.1, 1.1, 24, False),
                                    (120, 22, 10.7, 1.0, -34, True), (240, 26, 10.8, 1.2, 30, True), (60, 18, 10.7, 0.9, -22, True)):
        g = lathe([(R + 0.0, z0), (R + 0.04, z0), (R + 0.04, z0 + h), (R + 0.0, z0 + h)], 4, a0, a0 + w, closed=True)
        c = P(R, a0 + w / 2, z0 if not fr else z0 + h)
        g.matrix(T(c) @ rz(a0 + w / 2) @ ry(tilt) @ rz(-(a0 + w / 2)) @ T(-c))
        (F if fr else S)(g, "M_PaintWhite", 0.4)
    # raceway along the top-left, snapped at the break
    S(box(0.14, 0.34, 7.6, 0.03).tf(loc=P(R + 0.05, 200, 5.4), rot=(0, 0, 200)), "M_PaintGrey")
    S(box(0.14, 0.34, 1.3, 0.03).tf(loc=P(R + 0.3, 200, 9.8), rot=(0, 22, 200)), "M_PaintGrey")
    for z in (2.0, 3.4, 5.0, 6.6, 8.2):
        S(box(0.18, 0.44, 0.12, 0.02).tf(loc=P(R + 0.05, 200, z), rot=(0, 0, 200)), "M_DarkMetal")
    F(box(0.14, 0.34, 2.3, 0.03).tf(loc=P(R + 0.05, 200, 12.6), rot=(0, 0, 200)), "M_PaintGrey")
    # windows + crew hatch on the fore section
    for (a, z, r) in ((140, 13.0, 0.26), (180, 13.2, 0.3), (220, 13.0, 0.26), (100, 12.9, 0.22)):
        fr, gl = porthole(r)
        F(fr.matrix(polar(R - 0.01, a, z)), "M_DarkMetal"); F(gl.matrix(polar(R - 0.01, a, z)), "M_Glass")
    F(hull_plate(R, 0.035, 12.0, 13.4, 244, 282), "M_DarkMetal")
    F(hull_plate(R + 0.03, 0.05, 12.1, 13.3, 247, 279, ch=0.03), "M_PaintGrey")
    for a in (160, 250):
        fr, gl = porthole(0.2)
        S(fr.matrix(polar(R - 0.01, a, 8.0 if a == 160 else 2.9)), "M_DarkMetal"); S(gl.matrix(polar(R - 0.01, a, 8.0 if a == 160 else 2.9)), "M_Glass")
    for a in (135, 225, 315):
        b, n = rcs_pod()
        F(b.matrix(polar(R - 0.03, a, 13.3)), "M_PaintGrey"); F(n.matrix(polar(R - 0.03, a, 13.3)), "M_Scorched")
    for a in (170, 290):
        b, n = rcs_pod()
        S(b.matrix(polar(R, a, 2.9)), "M_PaintGrey"); S(n.matrix(polar(R, a, 2.9)), "M_Scorched")
    # broken antenna mast on top
    A.add(pipe([W(P(R - 0.05, 185, 7.2)), W(P(R + 0.9, 185, 7.2)), W(P(R + 1.2, 170, 7.9)), W(P(R + 0.7, 160, 8.8))], 0.04, 0.12), "M_DarkMetal")

    # ---- engines at -X
    b, rg = bell(1.0, 24)
    S(b.tf(loc=(0, 0, 1.25)), "M_Steel"); S(rg.tf(loc=(0, 0, 1.25)), "M_DarkMetal")
    for i, a in enumerate((20, 110, 200, 290)):
        b, rg = bell(0.9, 20)
        tilt = ry(22) @ rx(-12) if i == 1 else (rx(9) if i == 3 else Matrix.Identity(4))
        M = T(P(1.32, a, 1.25)) @ rz(a + 50) @ tilt
        S(b.matrix(M), "M_Steel"); S(rg.matrix(M), "M_DarkMetal")
    S(lathe([(2.12, 0.88), (2.44, 0.88), (2.5, 1.0), (2.44, 1.06), (2.12, 1.06)], 48, closed=True).deform(crumpler(99, 1, [])), "M_Scorched")

    # ---- crumpled landing legs (attach near ship z 3.3)
    def leg(pts, r0, braces, pad_rot, mat="M_PaintWhite"):
        wp = [W(p) for p in pts]
        A.add(sweep(fillet(wp[:3], 0.25, 4), r=r0, segs=10), mat, uvs=0.5)
        A.add(sweep(fillet(wp[2:], 0.2, 4) if len(wp) > 3 else [wp[-2].lerp(wp[-1], 0.5), wp[-1]], r=r0 * 0.62, segs=10), "M_Steel")
        A.add(sweep([wp[2].lerp(wp[1], 0.12), wp[2].lerp(wp[-1] if len(wp) == 3 else wp[3], 0.1)], r=r0 * 1.2, segs=10), "M_DarkMetal")
        for (b0, b1, br) in braces:
            A.add(sweep(fillet([W(q) for q in ([b0] + br + [b1])], 0.2, 3), r=0.07, segs=8), "M_DarkMetal")
        e = wp[-1]
        pm = T(e) @ Euler([math.radians(v) for v in pad_rot]).to_matrix().to_4x4()
        place(A, foot_pad(0.7).tf(loc=(0, 0, -0.3)), "M_DarkMetal", pm)
        place(A, cyl(0.2, 0.3, 12, bevel=0.03).tf(loc=(0, 0, -0.1)), "M_Steel", pm)

    # upper +Y leg: sticks up, bent over
    leg([P(R - 0.05, 135, 3.6), P(3.6, 135, 2.6), P(4.6, 139, 1.7), P(5.3, 128, 0.5)], 0.24,
        [(P(R - 0.05, 113, 1.6), P(4.5, 138, 1.75), []), (P(R - 0.05, 157, 1.6), P(4.2, 150, 2.4), [P(3.4, 160, 1.7)])], (20, -65, 30))
    # upper -Y leg: snapped, hanging
    leg([P(R - 0.05, 225, 3.6), P(3.5, 226, 2.7), P(4.1, 240, 2.3), P(4.2, 262, 1.2)], 0.24,
        [(P(R - 0.05, 203, 1.6), P(3.6, 215, 2.2), []), (P(R - 0.05, 247, 1.6), P(4.0, 244, 2.2), [])], (-100, 10, 0))
    # lower +Y leg: crushed sideways on the ground
    leg([P(R - 0.05, 48, 3.5), P(3.25, 50, 2.8), P(3.7, 56, 1.9), P(4.3, 60, 0.7)], 0.24,
        [(P(R - 0.05, 68, 1.6), P(3.6, 57, 1.9), [P(3.3, 70, 1.3)])], (62, 18, 0))
    # lower -Y leg: folded under
    leg([P(R - 0.05, 312, 3.5), P(3.2, 310, 2.7), P(3.5, 303, 1.6), P(3.75, 296, 0.3)], 0.24,
        [(P(R - 0.05, 292, 1.6), P(3.4, 303, 1.7), [])], (-65, -15, 0))
    for a in (135, 225, 48, 312):
        S(box(0.75, 0.7, 1.4, 0.08).tf(loc=P(R + 0.1, a, 3.5), rot=(0, 24, a)), "M_PaintGrey")

    A.finish(views=[{"dir": (1.0, 0.85, 0.45)}, {"dir": (-0.75, 1.0, 0.4)}, {"dir": (0.3, -1.0, 0.5)},
                    {"pos": (-3.5, 9.5, 2.6), "target": (-2.5, 1.5, 2.2), "lens": 28},
                    {"pos": (4.5, 7.5, 4.5), "target": (1.6, 0, 2.2), "lens": 30}])


if __name__ == "__main__":
    run(cli_names())
