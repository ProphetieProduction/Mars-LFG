"""MegaJam2026: SM_Capsule (hollow, walkable) and SM_CapsuleHatch.

Capsule coords (Blender): floor z=0.25, doorway +X (y -0.5..0.5, z 0.25..2.20),
porthole +Y (dia 0.7, centre z 1.75). Hatch origin = capsule-local (HATCH_X, 0, 0.25).
"""
import math, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mjlib import *

SEG = 48
FLOOR = 0.25
DOOR_W = 1.0
DOOR_Z0, DOOR_Z1 = 0.25, 2.20
HATCH_X = 1.72
KO = 0.36 / 2.15
KI = 0.36 / 2.22
OUT_SHIELD = [(0, 0), (1.2, 0.02), (1.62, 0.10), (1.80, 0.28), (1.80, 0.36), (1.78, 0.40), (1.78 - 0.22 * KO, 0.62)]
OUT_WALL = [(1.78 - 0.22 * KO, 0.62), (1.42, 2.55), (1.30, 2.72), (0.80, 3.0), (0.62, 3.04), (0.62, 3.2), (0.5, 3.2), (0.5, 3.1), (0, 3.1)]
INNER = [(0, 2.85), (0.6, 2.85), (1.30, 2.47), (1.66, 0.25), (0, 0.25)]


def r_out(z):
    return 1.78 - (z - 0.40) * KO


def r_in(z):
    return 1.66 - (z - 0.25) * KI


def _pl_dist(r, z, pl):
    best = 1e9
    for (a, b) in zip(pl[:-1], pl[1:]):
        ax, az = a; bx, bz = b
        dx, dz = bx - ax, bz - az
        t = max(0.0, min(1.0, ((r - ax) * dx + (z - az) * dz) / (dx * dx + dz * dz)))
        best = min(best, math.hypot(r - (ax + t * dx), z - (az + t * dz)))
    return best


def classify(f):
    c = f.calc_center_median()
    r = math.hypot(c.x, c.y)
    di = _pl_dist(r, c.z, INNER)
    ds = _pl_dist(r, c.z, OUT_SHIELD)
    dw = _pl_dist(r, c.z, OUT_WALL)
    m = min(di, ds, dw)
    if m > 0.035:
        return "frame"
    if m == di:
        return "floor" if (c.z < FLOOR + 0.02 and f.normal.z > 0.7) else "inner"
    return "shield" if m == ds else "wall"


def split(g, keyfn):
    g.bm.normal_update()
    g.bm.faces.index_update()
    keys = {}
    for f in g.bm.faces:
        keys.setdefault(keyfn(f), set()).add(f.index)
    out = {}
    for k, s in keys.items():
        b = g.bm.copy()
        b.faces.index_update()
        bmesh.ops.delete(b, geom=[f for f in b.faces if f.index not in s], context="FACES")
        ng = Geo(b)
        ng.uv = g.uv
        out[k] = ng
    return out


def shell():
    prof = OUT_SHIELD + OUT_WALL[1:] + INNER
    g = lathe(prof, SEG, closed=True)
    print('SHELL volume', g.bm.calc_volume(signed=True))
    return g


def boxat(x0, x1, y0, y1, z0, z1):
    return box(x1 - x0, y1 - y0, z1 - z0).tf(loc=((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2))


SKIN = {"wall": "M_PaintWhite", "shield": "M_Scorched", "inner": "M_Padding", "floor": "M_TreadPlate", "frame": "M_DarkMetal"}


def radial(A, items, ang, r, z):
    """items: [(geo in local frame where +X = radial out, mat)]"""
    for g, m in items:
        A.add(g, m, (r * math.cos(math.radians(ang)), r * math.sin(math.radians(ang)), z), (0, 0, ang))


def nozzle(r0=0.022, r1=0.055, L=0.1):
    return lathe([(r0, 0), (r0 + 0.012, 0), (r1 + 0.006, L), (r1, L), (r0, 0.02)], 12, closed=True)


@asset("Places")
def SM_Capsule(A):
    s = shell()
    s = boolean(s, boxat(1.0, 2.6, -DOOR_W / 2, DOOR_W / 2, DOOR_Z0, DOOR_Z1))
    port = cyl(0.35, 1.4, 28).tf(loc=(0, 0.9, 1.75), rot=(-90, 0, 0))
    s = boolean(s, port)
    for k, g in split(s, classify).items():
        A.add(g, SKIN[k])
    slope = math.degrees(math.atan(KO))

    # ---- porthole: glass pane + outer/inner frame rings + bolts
    ymid = (r_out(1.75) + r_in(1.75)) / 2
    A.add(cyl(0.352, 0.02, 28).tf(rot=(-90, 0, 0)), "M_Glass", (0, ymid - 0.01, 1.75))
    A.add(ring(0.44, 0.345, 0.05, 28, 0.012).tf(rot=(-90 - slope, 0, 0)), "M_DarkMetal", (0, r_out(1.75) - 0.012, 1.75))
    A.add(ring(0.42, 0.345, 0.03, 28, 0.008).tf(rot=(90 - slope, 0, 0)), "M_Steel", (0, r_in(1.75) + 0.012, 1.75))
    for k in range(12):
        a = k * math.pi / 6
        A.add(cyl(0.016, 0.02, 6).tf(rot=(-90 - slope, 0, 0)), "M_Steel",
              (0.395 * math.cos(a), r_out(1.75 + 0.395 * math.sin(a)) + 0.03, 1.75 + 0.395 * math.sin(a)))

    # ---- door frame (outside) + lintel lamp + hinge plates + grab bars
    for sy in (-1, 1):
        y = sy * (DOOR_W / 2 + 0.05)
        A.add(sweep([(r_out(0.40) + 0.02, y, 0.30), (r_out(2.2) + 0.02, y, 2.26)], profile=rect_profile(0.09, 0.07), up=(1, 0, 0)), "M_PaintOrange")
        A.add(pipe([(r_out(1.0) + 0.01, sy * 0.72, 1.0), (r_out(1.0) + 0.1, sy * 0.72, 1.0), (r_out(1.6) + 0.1, sy * 0.72, 1.6), (r_out(1.6) + 0.01, sy * 0.72, 1.6)], 0.016, 0.05, 8), "M_Steel")
    A.add(box(0.09, DOOR_W + 0.19, 0.08, 0.012), "M_PaintOrange", (r_out(2.26) + 0.02, 0, 2.27), (0, -slope, 0))
    A.add(box(0.06, 0.36, 0.05, 0.012), "M_Lamp", (r_out(2.42) + 0.03, 0, 2.42), (0, -slope, 0))
    A.add(box(0.08, 0.42, 0.08, 0.012), "M_DarkMetal", (r_out(2.42) + 0.0, 0, 2.43), (0, -slope, 0))
    for z in (0.75, 1.85):
        A.add(box(0.03, 0.12, 0.16, 0.006), "M_Steel", (r_out(z) + 0.045, -DOOR_W / 2 - 0.1, z), (0, -slope, 0))
    # ---- entry ramp (walkable, 13 deg) with side curbs
    ramp = prism([(1.70, 0.0), (2.85, 0.0), (2.85, 0.02), (1.80, FLOOR), (1.70, FLOOR)], 1.2)
    A.add(ramp, "M_TreadPlate")
    for sy in (-1, 1):
        A.add(prism([(1.74, 0.0), (2.87, 0.0), (2.87, 0.06), (1.80, FLOOR + 0.05), (1.74, FLOOR + 0.05)], 0.06, 0.008), "M_Hazard", (0, sy * 0.63, 0))
    # threshold strip
    A.add(boxat(1.60, 1.80, -0.5, 0.5, FLOOR - 0.03, FLOOR + 0.004), "M_Steel")

    # ---- exterior stringers
    for k in range(24):
        ang = k * 15 + 7.5
        if abs(ang) < 30 or ang > 330 or abs(ang - 90) < 18:
            continue
        a = math.radians(ang)
        cz, sz = math.cos(a), math.sin(a)
        z0, z1 = 0.66, 2.52
        A.add(sweep([((r_out(z0) + 0.008) * cz, (r_out(z0) + 0.008) * sz, z0), ((r_out(z1) + 0.008) * cz, (r_out(z1) + 0.008) * sz, z1)],
                    profile=rect_profile(0.045, 0.03), up=(cz, sz, 0)), "M_PaintWhite")
    # belt rings
    # belt ring, cut where the doorway is (it used to cross the opening and block the way out)
    belt = ring(r_out(0.62) + 0.03, r_out(0.62) - 0.03, 0.06, SEG, 0.01).tf(loc=(0, 0, 0.60))
    A.add(boolean(belt, boxat(1.0, 2.6, -DOOR_W / 2 - 0.07, DOOR_W / 2 + 0.07, 0.4, 0.9)), "M_DarkMetal")
    A.add(lathe([(1.40, 2.52), (1.45, 2.52), (1.45, 2.58), (1.40, 2.60)], SEG), "M_PaintOrange")
    # ---- RCS quads
    for ang in (45, 135, 225, 315):
        z = 1.25
        items = [(box(0.12, 0.36, 0.40, 0.03).tf(loc=(0.03, 0, 0), rot=(0, -slope, 0)), "M_PaintGrey"),
                 (box(0.03, 0.26, 0.30, 0.008).tf(loc=(0.10, 0, 0), rot=(0, -slope, 0)), "M_DarkMetal"),
                 (nozzle().tf(loc=(0.13, 0, 0.17)), "M_Steel"),
                 (nozzle().tf(loc=(0.11, 0, -0.17), rot=(180, 0, 0)), "M_Steel"),
                 (nozzle().tf(loc=(0.12, 0.16, 0), rot=(-90, 0, 0)), "M_Steel"),
                 (nozzle().tf(loc=(0.12, -0.16, 0), rot=(90, 0, 0)), "M_Steel"),
                 (nozzle(0.018, 0.04, 0.07).tf(loc=(0.11, 0, 0), rot=(0, 90, 0)), "M_Steel")]
        radial(A, items, ang, r_out(z), z)
        # scorch plate below
        radial(A, [(box(0.02, 0.3, 0.3, 0.005).tf(loc=(0.0, 0, 0), rot=(0, -slope, 0)), "M_Scorched")], ang, r_out(z - 0.38) + 0.004, z - 0.38)
    # ---- parachute riser fittings + mortar tubes on the shoulder
    sh = math.degrees(math.atan2(0.50, 0.28))  # shoulder tilt
    for ang in (60, 180, 300):
        items = [(box(0.16, 0.14, 0.05, 0.012).tf(rot=(0, 29, 0)), "M_DarkMetal"),
                 (box(0.03, 0.03, 0.12, 0.006).tf(loc=(0.0, -0.045, 0.06)), "M_Steel"),
                 (box(0.03, 0.03, 0.12, 0.006).tf(loc=(0.0, 0.045, 0.06)), "M_Steel"),
                 (cyl(0.014, 0.14, 8).tf(loc=(0, -0.07, 0.10), rot=(-90, 0, 0)), "M_Steel"),
                 (torus(0.05, 0.012, 14, 6).tf(loc=(0.0, 0, 0.13), rot=(90, 0, 0)), "M_Steel"),
                 (sweep(fillet([(0.0, 0, 0.17), (0.05, 0, 0.3), (0.2, 0, 0.26), (0.36, 0, -0.02), (0.5, 0.05, -0.18)], 0.08, 4),
                        profile=rect_profile(0.05, 0.008), up=(0, 1, 0)), "M_Strap")]
        radial(A, items, ang, 1.05, 2.88)
    for ang in (0, 120, 240):
        items = [(ring(0.11, 0.09, 0.16, 14, 0.006).tf(rot=(0, 29, 0)), "M_DarkMetal"),
                 (cyl(0.09, 0.05, 14).tf(rot=(0, 29, 0)), "M_Scorched")]
        radial(A, items, ang, 1.0, 2.86)
    # ---- docking tunnel top: ring, bolts, hatch cover with handle
    A.add(ring(0.66, 0.60, 0.05, 32, 0.01), "M_DarkMetal", (0, 0, 3.06))
    A.add(cyl(0.44, 0.03, 24, bevel=0.008), "M_PaintGrey", (0, 0, 3.1))
    A.add(pipe([(-0.15, 0, 3.12), (-0.15, 0, 3.19), (0.15, 0, 3.19), (0.15, 0, 3.12)], 0.014, 0.04, 6), "M_Steel")
    for k in range(12):
        a = k * math.pi / 6
        A.add(cyl(0.022, 0.025, 6), "M_Steel", (0.56 * math.cos(a), 0.56 * math.sin(a), 3.2))
    # antenna + umbilical box
    radial(A, [(box(0.05, 0.3, 0.42, 0.015).tf(rot=(0, -slope, 0)), "M_PaintGrey"),
               (box(0.03, 0.2, 0.1, 0.006).tf(loc=(0.035, 0, 0.1), rot=(0, -slope, 0)), "M_Hazard"),
               (cyl(0.03, 0.05, 10).tf(loc=(0.03, 0.06, -0.1), rot=(0, 90, 0)), "M_Steel"),
               (cyl(0.03, 0.05, 10).tf(loc=(0.03, -0.06, -0.1), rot=(0, 90, 0)), "M_Steel")], 160, r_out(1.5), 1.5)
    radial(A, [(prism([(0, 0), (0.22, 0.05), (0.22, 0.12), (0.0, 0.3)], 0.012, 0.003), "M_PaintGrey")], 200, r_out(2.1) - 0.01, 2.1)

    # ---- interior
    # couch against -X wall (reclined), frame + cushions + harness
    A.add(boxat(-1.52, -0.82, -0.36, 0.36, FLOOR, FLOOR + 0.24), "M_DarkMetal")
    A.add(box(0.66, 0.66, 0.11, 0.035), "M_Fabric", (-1.14, 0, FLOOR + 0.295), (0, -6, 0))
    A.add(box(0.13, 0.66, 0.95, 0.035), "M_Fabric", (-1.40, 0, FLOOR + 0.80), (0, -14, 0))
    A.add(box(0.14, 0.36, 0.24, 0.05), "M_Padding", (-1.27, 0, FLOOR + 1.38), (0, -14, 0))
    A.add(box(0.30, 0.56, 0.10, 0.03), "M_Fabric", (-0.76, 0, FLOOR + 0.20), (0, 24, 0))
    for sy in (-1, 1):
        A.add(box(0.5, 0.06, 0.07, 0.015), "M_DarkMetal", (-1.12, sy * 0.38, FLOOR + 0.47), (0, -4, 0))
        A.add(sweep(fillet([(-1.31, sy * 0.2, FLOOR + 1.22), (-1.27, sy * 0.17, FLOOR + 0.9), (-1.2, sy * 0.06, FLOOR + 0.45)], 0.1, 3),
                    profile=rect_profile(0.05, 0.008), up=(1, 0, 0)), "M_Strap")
    A.add(box(0.05, 0.09, 0.06, 0.012), "M_Steel", (-1.17, 0, FLOOR + 0.42))
    # console on the -Y side: pedestal + sloped panel with screen and guarded switches
    cx, cy = 0.15, -1.22
    A.add(boxat(cx - 0.33, cx + 0.33, cy - 0.2, cy + 0.14, FLOOR, FLOOR + 0.78), "M_PaintGrey")
    A.add(prism([(-0.36, 0.0), (0.36, 0.0), (0.36, 0.04), (-0.36, 0.04)], 0.4, 0.008).tf(rot=(-30, 0, 0)), "M_DarkMetal", (cx, cy + 0.02, FLOOR + 0.88))
    A.add(box(0.36, 0.22, 0.012).fit_uv().tf(rot=(-30, 0, 0)), "M_Screen", (cx - 0.1, cy + 0.035, FLOOR + 0.915))
    for i in range(4):
        A.add(cyl(0.02, 0.03, 8, bevel=0.004).tf(rot=(-30, 0, 0)), ("M_PaintOrange", "M_PaintWhite", "M_Hazard", "M_PaintWhite")[i],
              (cx + 0.16 + (i % 2) * 0.09, cy + 0.07 + (i // 2) * -0.085, FLOOR + 0.865 + (i // 2) * 0.05))
    A.add(pipe([(cx - 0.3, cy + 0.2, FLOOR + 0.80), (cx - 0.3, cy + 0.27, FLOOR + 0.84), (cx + 0.3, cy + 0.27, FLOOR + 0.84), (cx + 0.3, cy + 0.2, FLOOR + 0.80)], 0.013, 0.04, 6), "M_Steel")
    A.add(box(0.3, 0.02, 0.2, 0.004), "M_Hazard", (cx, cy + 0.145, FLOOR + 0.45))
    # stowage lockers under the porthole (+Y)
    for i, x in enumerate((-0.45, 0.0, 0.45)):
        A.add(boxat(x - 0.21, x + 0.21, 1.14, 1.50, FLOOR, FLOOR + 0.62), "M_PaintWhite")
        A.add(boxat(x - 0.18, x + 0.18, 1.125, 1.145, FLOOR + 0.08, FLOOR + 0.56), "M_PaintGrey")
        A.add(box(0.12, 0.02, 0.025, 0.006), "M_Steel", (x, 1.115, FLOOR + 0.48))
    A.add(boxat(-0.68, 0.68, 1.12, 1.52, FLOOR + 0.62, FLOOR + 0.66), "M_DarkMetal")
    # oxygen bottles strapped by the couch, cable conduit ring, ceiling lamp ring + top hatch
    for sy in (-1, 1):
        g = lathe([(0, 0), (0.07, 0.01), (0.09, 0.05), (0.09, 0.5), (0.05, 0.58), (0.03, 0.6), (0.03, 0.66), (0, 0.66)], 12, closed=False)
        A.add(g, "M_PaintOrange" if sy > 0 else "M_PaintWhite", (-1.15, sy * 0.78, FLOOR))
        A.add(ring(0.10, 0.085, 0.04, 12), "M_Strap", (-1.15, sy * 0.78, FLOOR + 0.34))
    A.add(torus(1.28, 0.03, SEG, 6, 25, 335), "M_DarkMetal", (0, 0, 2.38))
    A.add(ring(0.56, 0.42, 0.03, 32, 0.006), "M_Lamp", (0, 0, 2.82))
    A.add(cyl(0.40, 0.04, 24, bevel=0.008), "M_PaintGrey", (0, 0, 2.81))
    A.add(torus(0.16, 0.014, 16, 6), "M_Steel", (0, 0, 2.79))
    # inside handrails by the door
    for sy in (-1, 1):
        A.add(pipe([(r_in(1.0) - 0.0, sy * 0.68, 1.0), (r_in(1.0) - 0.09, sy * 0.68, 1.0), (r_in(1.7) - 0.09, sy * 0.68, 1.7), (r_in(1.7), sy * 0.68, 1.7)], 0.015, 0.05, 8), "M_Steel")
    A.finish(views=[{"dir": (1.0, 0.85, 0.45)}, {"pos": (1.0, 0.25, 1.75), "target": (-1.2, -0.5, 1.0), "lens": 14},
                    {"pos": (-0.9, -0.2, 1.7), "target": (1.7, 0.6, 1.3), "lens": 14}, {"dir": (-0.8, -1.0, 0.35)}])


@asset("Places")
def SM_CapsuleHatch(A):
    gap = 0.008
    s = shell()
    cut = boxat(1.0, 2.6, -DOOR_W / 2 + gap, DOOR_W / 2 - gap, DOOR_Z0 + gap, DOOR_Z1 - gap)
    s = boolean(s, cut, "INTERSECT")
    wz = 1.72
    s = boolean(s, cyl(0.14, 1.0, 20).tf(loc=(1.1, 0, wz), rot=(0, 90, 0)))
    O = (-HATCH_X, 0, -FLOOR)
    skin = dict(SKIN); skin["shield"] = "M_PaintWhite"; skin["frame"] = "M_PaintGrey"
    for k, g in split(s, classify).items():
        A.add(g, skin[k], O)
    slope = math.degrees(math.atan(KO))

    def P(x, y, z):
        return (x - HATCH_X, y, z - FLOOR)

    xm = (r_out(wz) + r_in(wz)) / 2
    A.add(cyl(0.142, 0.02, 20).tf(rot=(0, 90, 0)), "M_Glass", P(xm - 0.01, 0, wz))
    A.add(ring(0.20, 0.135, 0.035, 20, 0.008).tf(rot=(0, 90 - slope, 0)), "M_DarkMetal", P(r_out(wz) - 0.012, 0, wz))
    A.add(ring(0.19, 0.135, 0.025, 20, 0.006).tf(rot=(0, -90 - slope, 0)), "M_Steel", P(r_in(wz) + 0.01, 0, wz))
    # outer perimeter stiffener frame (orange) + cross ribs
    for sy in (-1, 1):
        y = sy * 0.43
        A.add(sweep([(r_out(0.42) + 0.012, y, 0.42), (r_out(2.1) + 0.012, y, 2.1)], profile=rect_profile(0.07, 0.035), up=(1, 0, 0)), "M_PaintOrange", O)
    for z in (0.45, 1.38, 2.08):
        A.add(box(0.035, 0.93, 0.07, 0.008), "M_PaintOrange", P(r_out(z) + 0.012, 0, z), (0, -slope, 0))
    # outside lever handle
    zh = 1.12
    A.add(cyl(0.07, 0.05, 14, bevel=0.01).tf(rot=(0, 90 - slope, 0)), "M_DarkMetal", P(r_out(zh), 0.25, zh))
    A.add(pipe([(r_out(zh) + 0.07, 0.25, zh), (r_out(zh) + 0.10, 0.25, zh), (r_out(zh) + 0.10, -0.12, zh + 0.0), (r_out(zh) + 0.05, -0.12, zh)], 0.018, 0.04, 8), "M_Steel", O)
    A.add(box(0.02, 0.2, 0.08, 0.005), "M_Hazard", P(r_out(zh - 0.18) + 0.004, 0.2, zh - 0.18), (0, -slope, 0))
    # hinge knuckles on -Y edge
    for z in (0.75, 1.85):
        A.add(cyl(0.028, 0.16, 10, bevel=0.005).tf(loc=(0, 0, -0.08), rot=(0, -slope, 0)), "M_Steel", P(r_out(z) + 0.035, -0.47, z))
        A.add(box(0.02, 0.14, 0.12, 0.005), "M_Steel", P(r_out(z) + 0.02, -0.40, z), (0, -slope, 0))
    # inside wheel + spokes + latch bars
    zi = 1.15
    A.add(torus(0.15, 0.016, 20, 6).tf(rot=(0, 90 - slope, 0)), "M_Steel", P(r_in(zi) - 0.08, 0, zi))
    A.add(cyl(0.035, 0.09, 10).tf(rot=(0, -90 - slope, 0)), "M_DarkMetal", P(r_in(zi), 0, zi))
    for a in (0, 60, 120):
        A.add(cyl(0.01, 0.30, 6, base=False).tf(rot=(a, 0, 0)).tf(rot=(0, -slope, 0)), "M_Steel", P(r_in(zi) - 0.08, 0, zi))
    for sy in (-1, 1):
        A.add(box(0.03, 0.2, 0.05, 0.008), "M_DarkMetal", P(r_in(zi) - 0.02, sy * 0.36, zi), (0, -slope, 0))
    A.finish(views=[{"dir": (1.0, 0.7, 0.3)}, {"dir": (-1.0, 0.6, 0.3)}])


if __name__ == "__main__":
    run(cli_names())
