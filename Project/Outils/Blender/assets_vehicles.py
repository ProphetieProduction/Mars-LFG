"""MegaJam2026 vehicles: SM_Truck (unbranded 6-wheel utility rover truck, front = +X)."""
import math, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mjlib import *

WR = 0.52          # wheel outer radius (axle height)
AX = (1.75, -0.45, -1.75)
WY = 0.98          # wheel centre |y|


def boxat(x0, x1, y0, y1, z0, z1, bevel=0.0):
    return box(x1 - x0, y1 - y0, z1 - z0, bevel).tf(loc=((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2))


def wheel(A, x, y):
    s = 1 if y > 0 else -1
    tyre = lathe([(0.30, -0.19), (0.44, -0.21), (0.495, -0.16), (0.495, 0.16), (0.44, 0.21), (0.30, 0.19)], 24, closed=True, u_repeat=3.0)
    A.add(tyre.tf(rot=(90, 0, 0)), "M_Rubber", (x, y, WR))
    for k in range(18):
        a = k * 20.0
        off = 0.09 if k % 2 else -0.09
        lug = box(0.10, 0.24, 0.05, 0.012).tf(rot=(0, 0, 18 if k % 2 else -18)).tf(loc=(0, off, 0))
        A.add(lug, "M_Rubber", (x + 0.5 * math.cos(math.radians(a)), y, WR + 0.5 * math.sin(math.radians(a))), (0, 90 - a, 0))
    A.add(cyl(0.31, 0.34, 16, bevel=0.02, base=False).tf(rot=(90, 0, 0)), "M_Steel", (x, y, WR))
    A.add(cyl(0.12, 0.06, 12, bevel=0.012).tf(rot=(-90 * s, 0, 0)), "M_PaintOrange", (x, y + s * 0.17, WR))
    for k in range(6):
        a = math.radians(k * 60)
        A.add(cyl(0.025, 0.03, 6).tf(rot=(-90 * s, 0, 0)), "M_DarkMetal", (x + 0.2 * math.cos(a), y + s * 0.165, WR + 0.2 * math.sin(a)))
    # suspension: upper/lower arms + damper from chassis rail
    yi = s * 0.55
    for dz in (-0.1, 0.12):
        for dx in (-0.2, 0.2):
            A.add(sweep([(x + dx, yi, 0.68 + dz), (x, y - s * 0.2, WR + dz * 0.7)], r=0.03, segs=6), "M_DarkMetal")
    A.add(sweep([(x + 0.1, yi, 1.0), (x + 0.05, y - s * 0.24, WR + 0.05)], r=0.05, segs=8), "M_PaintOrange")
    A.add(sweep([(x + 0.1, yi, 1.0), (x + 0.075, s * 0.72, 0.8)], r=0.065, segs=8), "M_Steel")
    # fender
    f = lathe([(0.60, -0.24), (0.64, -0.24), (0.64, 0.24), (0.60, 0.24)], 10, 15, 165, closed=True)
    A.add(f.tf(rot=(90, 0, 0)), "M_PaintGrey", (x, y, WR))


def garf_badge(A, s, x0=2.05, z0=1.15):
    """Small GarfTruck badge on the cab side s (+1 / -1): white G on an orange disc, dark rim.
    Modelled, not a texture, so it costs nothing in the package. The G reads the right way on both sides."""
    y0 = s * 1.068                               # just inside the outer face of the cab's side band
    A.add(cyl(0.118, 0.010, 40, bevel=0.003).tf(rot=(-90 * s, 0, 0)), "M_DarkMetal", (x0, y0, z0))
    A.add(cyl(0.104, 0.014, 40, bevel=0.004).tf(rot=(-90 * s, 0, 0)), "M_PaintOrange", (x0, y0 + s * 0.010, z0))
    yg = y0 + s * 0.024                          # G sits on the disc face
    R = 0.062

    def at(h, v):                                # h = to the viewer's right, v = up, seen from that side
        return (x0 - s * h, yg, z0 + v)
    arc = [at(R * math.cos(math.radians(a)), R * math.sin(math.radians(a))) for a in range(40, 361, 10)]
    A.add(sweep(arc, profile=rect_profile(0.022, 0.012), up=(0, 1, 0)), "M_PaintWhite")
    A.add(sweep([at(R + 0.011, 0.0), at(0.008, 0.0)], profile=rect_profile(0.022, 0.012), up=(0, 1, 0)), "M_PaintWhite")


DRIVER_Y = 0.5   # the driver sits on the door side (+Y here; -Y in Unreal). The game's cab camera matches.


def cab_interior(A):
    """Inside the cab, seen from the driver's seat: floor, roof lining, back wall, door panels framing the
    windows, dashboard with its screens, steering wheel, two seats, console. The outer shell is single-sided,
    so from inside the windows show the outside."""
    W = 0.99  # inner half width
    A.add(boxat(0.58, 2.45, -W, W, 0.88, 0.94, 0.01), "M_TreadPlate")                      # floor
    A.add(boxat(0.55, 2.05, -W, W, 2.12, 2.15, 0.01), "M_PaintGrey")                       # roof lining
    A.add(boxat(0.52, 0.57, -W, W, 0.9, 2.15, 0.01), "M_PaintGrey")                        # back wall
    for sy in (-1, 1):
        y = sy * (W + 0.005)
        A.add(boxat(0.57, 2.45, y - 0.015, y + 0.015, 0.92, 1.48, 0.008), "M_PaintGrey")     # door panel, below the window
        A.add(boxat(0.57, 2.0, y - 0.015, y + 0.015, 2.06, 2.13), "M_PaintGrey")              # above the window
        A.add(boxat(0.57, 0.94, y - 0.015, y + 0.015, 1.48, 2.06), "M_PaintGrey")             # behind the window
        # 6 mm thicker than the panels it meets, so its faces stand 3 mm proud of theirs (brief 3.2 point 7: the pillar and
        # the panel above the window shared a plane at the top corner and flickered)
        A.add(prism([(2.2, 1.48), (2.5, 1.48), (2.06, 2.13), (1.86, 2.13)], 0.036), "M_DarkMetal", (0, y, 0))  # front pillar
        A.add(boxat(0.9, 2.2, y - sy * 0.02, y + sy * 0.0, 1.46, 1.5, 0.005), "M_DarkMetal")  # window sill
        A.add(box(0.22, 0.04, 0.05, 0.01), "M_Steel", (1.25, y - sy * 0.03, 1.3))             # door pull
    # dashboard across the cab, under the windscreen
    A.add(prism([(2.02, 0.94), (2.5, 0.94), (2.5, 1.4), (2.36, 1.5), (2.05, 1.52), (1.98, 1.46)], 2 * W, 0.01), "M_DarkMetal")
    A.add(boxat(2.05, 2.4, -W, W, 1.515, 1.53, 0.004), "M_Padding")                         # top pad
    # driver's instruments and the middle screen: lit faces
    A.add(boxat(1.98, 2.12, DRIVER_Y - 0.22, DRIVER_Y + 0.22, 1.5, 1.6, 0.02), "M_DarkMetal")  # binnacle, low under the windscreen
    A.add(box(0.01, 0.3, 0.07, 0.003).tf(rot=(0, -20, 0)), "M_Screen", (1.968, DRIVER_Y, 1.55))
    A.add(box(0.01, 0.26, 0.16, 0.003).tf(rot=(0, -25, 0)), "M_Screen", (1.972, 0.0, 1.36))
    for i in range(4):  # a row of switches
        A.add(box(0.03, 0.05, 0.03, 0.005), "M_PaintOrange" if i == 0 else "M_Steel", (2.03, -0.1 - 0.09 * i, 1.24))
    # steering wheel on its column, facing the driver
    hub = Vector((1.76, DRIVER_Y, 1.46))
    A.add(torus(0.165, 0.02, 40, 10).tf(rot=(0, -58, 0)), "M_DarkMetal", hub)
    for k in range(3):
        a = math.radians(90 + 120 * k)
        tip = Vector((0, 0.15 * math.cos(a), 0.15 * math.sin(a)))
        tip.rotate(Matrix.Rotation(math.radians(-58), 3, "Y"))
        A.add(sweep([hub, hub + tip], r=0.015, segs=6), "M_DarkMetal")
    A.add(cyl(0.05, 0.05, 12, base=False).tf(rot=(0, -58, 0)), "M_DarkMetal", hub)
    A.add(sweep([hub, (2.05, DRIVER_Y, 1.25)], r=0.035, segs=10), "M_DarkMetal")
    # seats and the console between them
    for sy in (-1, 1):
        y = sy * 0.5
        A.add(boxat(1.05, 1.55, y - 0.25, y + 0.25, 0.94, 1.12, 0.02), "M_DarkMetal")      # frame
        A.add(boxat(1.05, 1.55, y - 0.24, y + 0.24, 1.12, 1.24, 0.05), "M_CratePlastic")   # cushion
        A.add(box(0.12, 0.48, 0.72, 0.05).tf(rot=(0, -12, 0)), "M_CratePlastic", (1.02, y, 1.62))  # back
        A.add(box(0.1, 0.28, 0.18, 0.04).tf(rot=(0, -12, 0)), "M_CratePlastic", (0.94, y, 2.03))   # head rest
    A.add(boxat(1.1, 1.9, -0.17, 0.17, 0.94, 1.2, 0.03), "M_PaintGrey")                    # console
    A.add(boxat(1.12, 1.88, -0.15, 0.15, 1.2, 1.22, 0.01), "M_Padding")


# ---- the fuel tank, strapped on the cargo bed: the truck carries the fuel itself, there is no trailer
TANK_R = 0.62                       # radius
TANK_X = (-2.25, 0.05)              # rear and front ends
TANK_Z = 0.972 + 0.14 + TANK_R      # axis height: bed top + saddles
HOSE_OUT = (-2.68, 0.25, 1.62)      # the hose coupling over the tailgate; the game starts the hose there (AMJTruck::HoseOutlet)


def tank_body(r, L, dome, segs=28, nd=5):
    """Tank with elliptical ends along Z, base at z=0, total length L."""
    p = [(0, 0)]
    for i in range(1, nd + 1):
        a = math.pi / 2 * i / nd
        p.append((r * math.sin(a), dome * (1 - math.cos(a))))
    for i in range(nd, 0, -1):
        a = math.pi / 2 * i / nd
        p.append((r * math.sin(a), L - dome * (1 - math.cos(a))))
    p.append((0, L))
    return lathe(p, segs, closed=False)


def fuel_tank(A):
    R, (X0, X1), TZ = TANK_R, TANK_X, TANK_Z
    A.add(tank_body(R, X1 - X0, R * 0.5).tf(rot=(0, 90, 0)), "M_PaintWhite", (X0, 0, TZ))
    for x, m, h in ((-1.95, "M_PaintOrange", 0.09), (-0.25, "M_PaintOrange", 0.09), (-1.1, "M_PaintGrey", 0.04)):
        A.add(ring(R + 0.015, R - 0.02, h, 28, 0.006).tf(rot=(0, 90, 0)), m, (x - h / 2, 0, TZ))
    # saddles on the bed, and steel straps over the top down to the bed: the tank does not move
    for x in (-1.7, -0.6):
        sd = lathe([(R, 0), (R + 0.09, 0), (R + 0.09, 0.14), (R, 0.14)], 10, -55, 55, closed=True)
        A.add(sd.tf(rot=(0, 90, 0)), "M_PaintGrey", (x - 0.07, 0, TZ))
        A.add(boxat(x - 0.08, x + 0.08, -0.6, 0.6, 0.972, 1.16, 0.01), "M_DarkMetal")
        for sy in (-1, 1):
            A.add(prism([(x - 0.07, 0.972), (x + 0.07, 0.972), (x + 0.07, 1.42), (x - 0.07, 1.42)], 0.03), "M_DarkMetal", (0, sy * 0.6, 0))
        rr = R + 0.012
        hoop = [(x + 0.16, -0.66, 0.985)]
        hoop += [(x + 0.16, rr * math.sin(math.radians(a)), TZ + rr * math.cos(math.radians(a))) for a in range(-115, 116, 10)]
        hoop += [(x + 0.16, 0.66, 0.985)]
        A.add(sweep(fillet(hoop, 0.03, 3), profile=rect_profile(0.008, 0.07), up=(1, 0, 0)), "M_Steel")
        for sy in (-1, 1):
            A.add(cyl(0.025, 0.16, 8), "M_DarkMetal", (x + 0.16, sy * 0.66, 0.975))
            A.add(torus(0.035, 0.01, 10, 5).tf(rot=(90, 0, 0)), "M_Steel", (x + 0.16, sy * 0.66, 0.99))
    # hazard placards and a long stripe on both sides
    for sy in (-1, 1):
        a0 = 90 * sy - 16
        hz = lathe([(R + 0.002, 0), (R + 0.008, 0), (R + 0.008, 0.45), (R + 0.002, 0.45)], 4, a0, a0 + 32, closed=True)
        A.add(hz.tf(rot=(0, 90, 0)), "M_Hazard", (-1.45, 0, TZ))
        a1 = 90 * sy - 30 * sy - 3
        st = lathe([(R + 0.002, 0), (R + 0.007, 0), (R + 0.007, 1.5), (R + 0.002, 1.5)], 2, a1, a1 + 6, closed=True)
        A.add(st.tf(rot=(0, 90, 0)), "M_PaintOrange", (-1.85, 0, TZ))
    # top: manway and vent
    A.add(cyl(0.22, 0.1, 20), "M_PaintGrey", (-0.9, 0, TZ + R - 0.04))
    A.add(cyl(0.24, 0.035, 20, bevel=0.008), "M_PaintOrange", (-0.9, 0, TZ + R + 0.06))
    for k in range(8):
        a = 2 * math.pi * k / 8
        A.add(cyl(0.014, 0.014, 6), "M_Steel", (-0.9 + 0.2 * math.cos(a), 0.2 * math.sin(a), TZ + R + 0.095))
    A.add(pipe([(-1.6, 0, TZ + R - 0.02), (-1.6, 0, TZ + R + 0.16), (-1.72, 0, TZ + R + 0.16), (-1.72, 0, TZ + R + 0.1)], 0.022, 0.05, 8), "M_Steel")
    # level gauge on the +Y side (sight glass, lit bar = level)
    gx = -0.95
    A.add(boxat(gx - 0.05, gx + 0.05, R - 0.03, R + 0.0, TZ - 0.45, TZ + 0.42, 0.006), "M_DarkMetal")
    A.add(boxat(gx - 0.022, gx + 0.022, R, R + 0.006, TZ - 0.41, TZ + 0.1), "M_Lamp")
    A.add(boxat(gx - 0.022, gx + 0.022, R, R + 0.004, TZ + 0.1, TZ + 0.38), "M_PaintGrey")
    # valve cabinet behind the tank, the hose coupling over the tailgate
    A.add(boxat(-2.56, -2.3, -0.48, 0.48, 0.972, 1.5, 0.02), "M_PaintGrey")
    A.add(boxat(-2.58, -2.28, -0.5, 0.5, 1.5, 1.53, 0.008), "M_PaintOrange")
    for y in (-0.25, 0.05):
        A.add(cyl(0.035, 0.06, 10, base=False).tf(rot=(0, 90, 0)), "M_Steel", (-2.59, y, 1.4))
        A.add(torus(0.06, 0.01, 12, 5).tf(rot=(0, 90, 0)), "M_PaintOrange", (-2.62, y, 1.4))
    A.add(boxat(-2.57, -2.565, 0.15, 0.42, 1.33, 1.46), "M_Hazard")
    A.add(pipe([(X0 + 0.15, 0, TZ - 0.45), (-2.2, 0, 1.2), (-2.3, 0, 1.2)], 0.04, 0.06, 8), "M_Steel")
    hx, hy, hz_ = HOSE_OUT
    A.add(pipe([(-2.42, hy, 1.53), (-2.42, hy, hz_), (hx + 0.06, hy, hz_)], 0.035, 0.06, 8), "M_Steel")
    A.add(cyl(0.06, 0.08, 12, bevel=0.01, base=False).tf(rot=(0, 90, 0)), "M_DarkMetal", (hx + 0.04, hy, hz_))
    A.add(ring(0.065, 0.045, 0.03, 12).tf(rot=(0, 90, 0)), "M_PaintOrange", (hx - 0.01, hy, hz_))
    A.add(torus(0.05, 0.009, 10, 5), "M_PaintOrange", (-2.42, hy, hz_ - 0.05))


@asset("Vehicles")
def SM_Truck(A):
    cab_interior(A)
    for s in (-1, 1):
        garf_badge(A, s)
    for x in AX:
        for y in (-WY, WY):
            wheel(A, x, y)
    # chassis rails, cross members, belly pan, battery boxes
    for sy in (-1, 1):
        A.add(boxat(-2.5, 2.45, sy * 0.55 - 0.07, sy * 0.55 + 0.07, 0.58, 0.82, 0.015), "M_DarkMetal")
    for x in (-2.3, -1.1, 0.2, 1.1, 2.3):
        A.add(boxat(x - 0.06, x + 0.06, -0.55, 0.55, 0.62, 0.78), "M_DarkMetal")
    A.add(boxat(-1.3, 1.3, -0.45, 0.45, 0.40, 0.60, 0.03), "M_PaintGrey")
    for sy in (-1, 1):
        A.add(boxat(0.35, 1.05, sy * 0.72 - 0.2, sy * 0.72 + 0.2, 0.48, 0.92, 0.03), "M_PaintOrange")
        A.add(boxat(0.42, 0.98, sy * 0.93 - 0.01, sy * 0.93 + 0.01, 0.56, 0.84), "M_DarkMetal")
        A.add(box(0.14, 0.03, 0.03, 0.008), "M_Steel", (0.7, sy * 0.95, 0.8))
    # ---- cab (pressurised), x 0.5..2.6
    # The shell is built in panels, open where the glass is, so the driver sees out (the paint is two-sided).
    for sy in (-1, 1):
        y = sy * 1.03
        for outline in ([(0.50, 0.85), (2.42, 0.85), (2.60, 1.00), (2.60, 1.42), (2.55, 1.50), (0.50, 1.50)],  # below the window
                        [(0.50, 1.50), (0.95, 1.50), (0.95, 2.20), (0.50, 2.20)],                            # behind it
                        [(2.20, 1.50), (2.55, 1.50), (2.08, 2.20), (1.80, 2.20), (1.88, 2.05)],              # front pillar
                        [(0.95, 2.05), (1.88, 2.05), (1.80, 2.20), (0.95, 2.20)]):                           # above it
            A.add(prism(outline, 0.04), "M_PaintWhite", (0, y, 0))
    A.add(boxat(0.50, 2.10, -1.055, 1.055, 2.16, 2.205, 0.02), "M_PaintWhite")                # roof, 5 mm proud of the side panels (point 7)
    A.add(boxat(0.50, 0.54, -1.05, 1.05, 0.85, 2.20, 0.02), "M_PaintWhite")                  # back
    A.add(boxat(0.50, 2.42, -1.05, 1.05, 0.85, 0.89), "M_PaintWhite")                        # floor pan
    A.add(prism([(2.30, 0.85), (2.42, 0.85), (2.60, 1.00), (2.60, 1.42), (2.30, 1.42)], 2.10, 0.03), "M_PaintWhite")  # nose under the windscreen
    rake = math.degrees(math.atan2(2.20 - 1.42, 2.60 - 2.08))  # from horizontal
    wl = math.hypot(0.52, 0.78)
    cx, cz = (2.60 + 2.08) / 2, (1.42 + 2.20) / 2
    nx, nz = math.sin(math.radians(rake)), math.cos(math.radians(rake))
    # the glass fills the whole opening and runs under its frame and seal: the cab is pressurised, no gap anywhere
    A.add(box(wl + 0.03, 2.08, 0.03).tf(rot=(0, rake, 0)), "M_Glass", (cx + nx * 0.012, 0, cz + nz * 0.012))
    # windscreen frame (a ring, not a plate: the driver sees out through the glass)
    ws = [Vector((2.60, -0.99, 1.42)), Vector((2.60, 0.99, 1.42)), Vector((2.08, 0.99, 2.20)), Vector((2.08, -0.99, 2.20))]
    A.add(sweep([tuple(p + Vector((nx, 0, nz)) * 0.004) for p in ws], closed=True, profile=rect_profile(0.08, 0.03), up=(nx, 0, nz)), "M_DarkMetal")
    A.add(sweep([tuple(p + Vector((nx, 0, nz)) * 0.0) for p in ws], closed=True, profile=rect_profile(0.05, 0.05), up=(nx, 0, nz)), "M_Rubber")  # seal, glass to body
    A.add(box(wl - 0.1, 0.05, 0.05, 0.01).tf(rot=(0, rake, 0)), "M_DarkMetal", (cx + nx * 0.03, 0, cz + nz * 0.03))
    # no wipers on the body: they are SM_Wiper, turned by the game on their pivots (AMJTruck, brief 3.2 point 9)
    # side windows + door (+Y) with handle, hinges, step; mirrored plain panel on -Y
    for sy in (-1, 1):
        y = sy * 1.05
        A.add(prism([(0.95, 1.50), (2.20, 1.50), (1.88, 2.05), (0.95, 2.05)], 0.03), "M_Glass", (0, y + sy * 0.005, 0))
        A.add(sweep([(0.89, y - sy * 0.002, 1.44), (2.30, y - sy * 0.002, 1.44), (1.91, y - sy * 0.002, 2.11), (0.89, y - sy * 0.002, 2.11)], closed=True, profile=rect_profile(0.07, 0.025), up=(0, 1, 0)), "M_DarkMetal")  # frame only: the driver sees out
        A.add(boxat(0.56, 0.84, y - 0.02, y + 0.02, 1.0, 2.05, 0.01), "M_PaintGrey")
        A.add(prism([(0.86, 0.92), (2.34, 0.92), (2.50, 1.05), (2.50, 1.38), (0.86, 1.38)], 0.03, 0.008), "M_PaintOrange" if sy > 0 else "M_PaintWhite", (0, y + sy * 0.005, 0))
    yd = 1.05
    for (a, b) in (((0.88, 0.9), (0.88, 2.13)), ((0.88, 2.13), (1.9, 2.13)), ((2.33, 0.9), (2.33, 1.42)), ((0.88, 0.9), (2.33, 0.9))):
        A.add(sweep([(a[0], yd + 0.02, a[1]), (b[0], yd + 0.02, b[1])], profile=rect_profile(0.035, 0.02), up=(0, 1, 0)), "M_DarkMetal")
    A.add(pipe([(1.0, yd + 0.02, 1.22), (1.0, yd + 0.09, 1.22), (1.22, yd + 0.09, 1.22), (1.22, yd + 0.02, 1.22)], 0.016, 0.03, 8), "M_Steel")
    A.add(box(0.3, 0.012, 0.1, 0.004), "M_DarkMetal", (1.11, yd + 0.022, 1.22))
    for z in (1.05, 1.9):
        A.add(cyl(0.025, 0.14, 8, base=False), "M_Steel", (2.33 if z < 1.5 else 0.88, yd + 0.035, z))
    for sy in (-1, 1):
        A.add(boxat(1.0, 1.9, sy * 1.07 - 0.12, sy * 1.07 + 0.12, 0.55, 0.59), "M_TreadPlate")
        for x in (1.05, 1.85):
            A.add(sweep([(x, sy * 1.0, 0.86), (x, sy * 1.12, 0.57)], r=0.02, segs=6), "M_DarkMetal")
        # mirrors
        A.add(pipe([(2.3, sy * 1.06, 1.5), (2.4, sy * 1.25, 1.55), (2.4, sy * 1.25, 1.7)], 0.014, 0.04, 6), "M_DarkMetal")
        A.add(box(0.04, 0.16, 0.24, 0.015), "M_DarkMetal", (2.4, sy * 1.25, 1.78))
    # nose: grille slats, headlights, bumper, tow hooks, hazard strip
    A.add(boxat(2.58, 2.66, -0.6, 0.6, 1.02, 1.36, 0.01), "M_DarkMetal")
    for i in range(5):
        A.add(boxat(2.65, 2.68, -0.55, 0.55, 1.05 + i * 0.062, 1.085 + i * 0.062), "M_Steel")
    for sy in (-1, 1):
        A.add(boxat(2.58, 2.67, sy * 0.82 - 0.15, sy * 0.82 + 0.15, 1.1, 1.3, 0.02), "M_DarkMetal")
        A.add(boxat(2.66, 2.685, sy * 0.82 - 0.12, sy * 0.82 + 0.12, 1.13, 1.27), "M_Lamp")
        A.add(torus(0.07, 0.022, 12, 6).tf(rot=(0, 0, 0)), "M_PaintOrange", (2.74, sy * 0.5, 0.72))
        A.add(box(0.1, 0.08, 0.1, 0.015), "M_DarkMetal", (2.64, sy * 0.5, 0.72))
    A.add(boxat(2.42, 2.66, -1.15, 1.15, 0.6, 0.86, 0.04), "M_DarkMetal")
    A.add(boxat(2.655, 2.675, -1.0, 1.0, 0.76, 0.84), "M_Hazard")
    A.add(boxat(2.3, 2.62, -0.5, 0.5, 0.45, 0.6, 0.03), "M_Steel")
    # roof: light bar, rack rails, antenna, hatch, vents
    A.add(boxat(1.78, 1.94, -0.85, 0.85, 2.2, 2.34, 0.03), "M_DarkMetal")
    for i in range(6):
        y = -0.7 + i * 0.28
        A.add(boxat(1.93, 1.955, y - 0.11, y + 0.11, 2.225, 2.315), "M_Lamp")
    for sy in (-1, 1):
        A.add(pipe([(0.6, sy * 0.9, 2.2), (0.6, sy * 0.9, 2.3), (1.6, sy * 0.9, 2.3), (1.6, sy * 0.9, 2.2)], 0.02, 0.05, 6), "M_Steel")
    A.add(boxat(0.8, 1.45, -0.4, 0.4, 2.2, 2.25, 0.015), "M_PaintGrey")
    A.add(cyl(0.05, 0.06, 10, bevel=0.01), "M_DarkMetal", (0.7, -0.75, 2.2))
    A.add(cyl(0.008, 0.16, 6, r2=0.005), "M_Steel", (0.7, -0.75, 2.24))
    A.add(cyl(0.16, 0.05, 14, bevel=0.012), "M_PaintWhite", (0.75, 0.6, 2.2))
    # rear cab wall detail: life-support pack + pipes
    A.add(boxat(0.30, 0.50, -0.7, 0.7, 1.05, 2.0, 0.03), "M_PaintGrey")
    for y in (-0.45, 0.0, 0.45):
        A.add(cyl(0.11, 0.8, 12, bevel=0.03), "M_PaintOrange" if y == 0 else "M_Steel", (0.24, y, 1.1))
    A.add(pipe([(0.3, -0.85, 1.0), (0.3, -0.85, 2.1), (0.42, -0.85, 2.22), (0.9, -0.85, 2.22)], 0.03, 0.08, 8), "M_Steel")
    # ---- cargo bed x -2.6..0.2
    A.add(boxat(-2.60, 0.20, -1.12, 1.12, 0.86, 0.96, 0.015), "M_PaintGrey")
    A.add(boxat(-2.55, 0.15, -1.06, 1.06, 0.955, 0.972), "M_TreadPlate")
    for sy in (-1, 1):
        for x in (-2.52, -1.6, -0.7, 0.12):
            A.add(boxat(x - 0.035, x + 0.035, sy * 1.08 - 0.035, sy * 1.08 + 0.035, 0.96, 1.45, 0.008), "M_DarkMetal")
        for z in (1.2, 1.45):
            A.add(sweep([(-2.55, sy * 1.08, z), (0.15, sy * 1.08, z)], r=0.028, segs=8), "M_PaintOrange" if z > 1.3 else "M_Steel")
        A.add(boxat(-2.5, 0.1, sy * 1.085 - 0.012, sy * 1.085 + 0.012, 0.97, 1.13), "M_PaintGrey")
        # tie-down rings + side marker
        for x in (-2.0, -1.1, -0.3):
            A.add(torus(0.045, 0.01, 10, 5).tf(rot=(90, 0, 0)), "M_Steel", (x, sy * 1.135, 0.9))
        A.add(boxat(-2.58, -2.3, sy * 1.121, sy * 1.127, 0.87, 0.95), "M_Hazard")
    # tailgate + rear lamps + tow hitch
    A.add(boxat(-2.61, -2.57, -1.05, 1.05, 0.97, 1.3, 0.01), "M_PaintGrey")
    for y in (-0.6, 0.0, 0.6):
        A.add(boxat(-2.635, -2.61, y - 0.2, y + 0.2, 1.02, 1.25, 0.008), "M_PaintWhite")
    for sy in (-1, 1):
        A.add(boxat(-2.63, -2.6, sy * 0.95 - 0.1, sy * 0.95 + 0.1, 0.7, 0.8), "M_Lamp")
    A.add(boxat(-2.62, -2.45, -1.1, 1.1, 0.62, 0.84, 0.03), "M_DarkMetal")
    A.add(boxat(-2.78, -2.6, -0.06, 0.06, 0.64, 0.74, 0.01), "M_Steel")
    A.add(torus(0.07, 0.022, 12, 6), "M_PaintOrange", (-2.83, 0, 0.69))
    # headboard rack behind the cab, then the fuel tank on the bed
    for sy in (-1, 1):
        A.add(sweep([(0.12, sy * 0.95, 0.96), (0.12, sy * 0.95, 2.05)], profile=rect_profile(0.06, 0.06)), "M_DarkMetal")
    for z in (1.5, 1.78, 2.05):
        A.add(sweep([(0.12, -0.95, z), (0.12, 0.95, z)], profile=rect_profile(0.05, 0.05)), "M_DarkMetal")
    fuel_tank(A)
    A.finish(views=[{"dir": (1.0, 0.85, 0.4)}, {"dir": (-1.0, -0.8, 0.45)}])


@asset("Vehicles")
def SM_Wiper(A):
    """One windscreen wiper: the pivot at the origin, the arm and the blade along +X, the glass under it (-Z).
    The blade wipes from 0.14 to 0.72 m off the pivot; AMJTruck lays it on the windscreen and swings it."""
    A.add(cyl(0.024, 0.022, 16, bevel=0.005), "M_DarkMetal")                                   # pivot cap
    A.add(cyl(0.011, 0.012, 10), "M_Steel", (0, 0, 0.022))                                     # its nut
    A.add(sweep([(0.0, 0, 0.024), (0.30, 0, 0.034), (0.43, 0, 0.026)], r=0.008, segs=6), "M_DarkMetal")  # arm
    A.add(box(0.56, 0.016, 0.010, 0.002), "M_DarkMetal", (0.43, 0, 0.017))                     # blade holder
    for x in (0.22, 0.43, 0.64):
        A.add(box(0.03, 0.02, 0.012, 0.002), "M_DarkMetal", (x, 0, 0.013))                     # its claws
    A.add(box(0.58, 0.008, 0.012, 0.002), "M_Rubber", (0.43, 0, 0.006))                       # rubber lip, on the glass
    A.finish(views=[{"dir": (0.3, -1.0, 0.8)}, {"dir": (1.0, 0.4, 0.5)}])


if __name__ == "__main__":
    run(cli_names())
