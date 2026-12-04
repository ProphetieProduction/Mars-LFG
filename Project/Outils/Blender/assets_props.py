"""MegaJam2026 props: SM_ToolKit, SM_SupplyCrate, SM_PowerCell, SM_DrillControl."""
import math, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mjlib import *


def latch(A, loc, rot=(0, 0, 0)):
    A.add(box(0.012, 0.05, 0.07, 0.003), "M_Steel", loc, rot, uvs=4)
    A.add(box(0.02, 0.035, 0.02, 0.004), "M_DarkMetal", (loc[0], loc[1], loc[2] + 0.03), rot, uvs=4)


def handle_u(w, h, r=0.012, axis="x"):
    """U handle in the XZ plane, feet at z=0."""
    return pipe([(-w / 2, 0, 0), (-w / 2, 0, h), (w / 2, 0, h), (w / 2, 0, 0)], r=r, radius=h * 0.6, segs=8)


@asset("Props")
def SM_ToolKit(A):
    # 0.6 (X) x 0.4 (Y) x 0.3 (Z)
    A.add(box(0.60, 0.40, 0.19, 0.02, base=True), "M_PaintOrange", uvs=2)
    A.add(box(0.60, 0.40, 0.085, 0.02, base=True), "M_PaintOrange", (0, 0, 0.20), uvs=2)
    A.add(box(0.585, 0.385, 0.012, base=True), "M_DarkMetal", (0, 0, 0.189))  # gasket seam
    # corner bumpers
    for sx in (-1, 1):
        for sy in (-1, 1):
            A.add(box(0.06, 0.06, 0.295, 0.012, base=True), "M_DarkMetal", (sx * 0.28, sy * 0.18, 0), uvs=3)
    # lid ribs
    for i in range(5):
        A.add(box(0.035, 0.30, 0.012, 0.005, base=True), "M_PaintOrange", (-0.20 + i * 0.10, 0, 0.283), uvs=2)
    # front (−Y) latches + handle, hinges at +Y
    for x in (-0.19, 0.19):
        A.add(box(0.06, 0.014, 0.09, 0.004), "M_Steel", (x, -0.207, 0.195), uvs=4)
        A.add(box(0.045, 0.02, 0.025, 0.006), "M_DarkMetal", (x, -0.214, 0.225), uvs=4)
        A.add(cyl(0.012, 0.09, 8), "M_Steel", (x - 0.045, 0.205, 0.195), (0, 90, 0), uvs=4)
    h = handle_u(0.20, 0.045, 0.011)
    A.add(h, "M_Rubber", (0, -0.202, 0.225), (90, 0, 0), uvs=2)
    for x in (-0.1, 0.1):
        A.add(box(0.035, 0.012, 0.035, 0.004), "M_Steel", (x, -0.204, 0.225), uvs=4)
    # hazard label strip on lid + feet
    A.add(box(0.22, 0.10, 0.004, base=True), "M_Hazard", (0.0, -0.11, 0.2835), uvs=1.5)
    for sx in (-1, 1):
        for sy in (-1, 1):
            A.add(cyl(0.022, 0.012, 10), "M_Rubber", (sx * 0.22, sy * 0.13, -0.0))
    A.finish()


def canister(A, loc, r=0.075, L=0.42, mat="M_PaintWhite", rot=(0, 90, 0)):
    """Gas/water bottle lying along X by default, centred on loc."""
    p = [(0, 0), (r * 0.7, 0), (r, r * 0.35), (r, L - r * 0.9), (r * 0.8, L - r * 0.35), (r * 0.35, L - r * 0.12),
         (r * 0.35, L), (0, L)]
    g = lathe(p, 14, closed=False).tf(loc=(0, 0, -L / 2))
    A.add(g, mat, loc, rot, uvs=2)
    for t in (-0.25, 0.2):
        A.add(ring(r + 0.006, r - 0.002, 0.03, 14).tf(loc=(0, 0, t * L)), "M_DarkMetal", loc, rot, uvs=3)
    v = cyl(r * 0.22, 0.05, 8).tf(loc=(0, 0, L / 2))
    A.add(v, "M_Steel", loc, rot, uvs=3)
    k = box(r * 0.9, 0.02, 0.02, 0.004).tf(loc=(0, 0, L / 2 + 0.035))
    A.add(k, "M_PaintOrange", loc, rot, uvs=3)


@asset("Props")
def SM_SupplyCrate(A):
    # 0.8 x 0.6 x 0.5 with canisters on top
    A.add(box(0.80, 0.60, 0.36, 0.025, base=True), "M_CratePlastic", (0, 0, 0.03), uvs=1.6)
    A.add(box(0.82, 0.62, 0.06, 0.015, base=True), "M_CratePlastic", (0, 0, 0.36), uvs=1.6)
    # skids
    for y in (-0.22, 0.22):
        A.add(box(0.74, 0.08, 0.04, 0.008, base=True), "M_DarkMetal", (0, y, 0))
    # vertical corner posts and side ribs
    for sx in (-1, 1):
        for sy in (-1, 1):
            A.add(box(0.05, 0.05, 0.34, 0.01, base=True), "M_DarkMetal", (sx * 0.385, sy * 0.285, 0.03), uvs=2)
        for y in (-0.12, 0.12):
            A.add(box(0.02, 0.05, 0.28, 0.006, base=True), "M_CratePlastic", (sx * 0.405, y, 0.06), uvs=1.6)
    for sy in (-1, 1):
        for x in (-0.2, 0.0, 0.2):
            A.add(box(0.05, 0.02, 0.28, 0.006, base=True), "M_CratePlastic", (x, sy * 0.305, 0.06), uvs=1.6)
        # side handles
        A.add(handle_u(0.16, 0.035, 0.009), "M_Steel", (0.0, sy * 0.316, 0.30), (90 * -sy, 0, 0) if sy > 0 else (90, 0, 0), uvs=3)
    # straps around (two loops across Y)
    for x in (-0.27, 0.27):
        hw, hh = 0.318, 0.215
        loop = [(x, -hw, 0.03), (x, -hw, 0.03 + 2 * hh - 0.035), (x, hw, 0.03 + 2 * hh - 0.035), (x, hw, 0.03)]
        A.add(sweep(fillet(loop, 0.03, 3), profile=rect_profile(0.05, 0.006), up=(1, 0, 0)), "M_Strap")
        A.add(box(0.07, 0.05, 0.02, 0.005), "M_Steel", (x, -0.15, 0.435), uvs=4)
    # canisters on top: 2 oxygen (white) + 1 water (grey) in a cradle
    A.add(box(0.50, 0.50, 0.03, 0.008, base=True), "M_DarkMetal", (0.0, 0, 0.42), uvs=2)
    for i, (y, m) in enumerate([(-0.16, "M_PaintWhite"), (0.0, "M_PaintWhite"), (0.16, "M_PaintGrey")]):
        canister(A, (0.0, y, 0.45 + 0.07), 0.068, 0.44, m)
    for x in (-0.14, 0.12):
        A.add(sweep(fillet([(x, -0.25, 0.44), (x, -0.25, 0.60), (x, 0.25, 0.60), (x, 0.25, 0.44)], 0.05, 3),
                    profile=rect_profile(0.035, 0.005), up=(1, 0, 0)), "M_Strap")
    A.add(box(0.16, 0.004, 0.10), "M_Hazard", (0.22, -0.3005, 0.21), uvs=1.5)
    A.finish()


@asset("Props")
def SM_PowerCell(A):
    # 0.5 (X) x 0.3 (Y) x 0.35 (Z)
    A.add(box(0.44, 0.26, 0.24, 0.015, base=True), "M_PaintGrey", (0, 0, 0.04), uvs=2)
    # cooling fins along the long sides
    for i in range(13):
        x = -0.18 + i * 0.03
        A.add(box(0.008, 0.30, 0.19, 0.0, base=True), "M_DarkMetal", (x, 0, 0.065), uvs=2)
    # end caps (orange)
    for sx in (-1, 1):
        A.add(box(0.04, 0.30, 0.30, 0.012, base=True), "M_PaintOrange", (sx * 0.23, 0, 0.0), uvs=2)
        # carry handle on each end, above the cap
        A.add(handle_u(0.18, 0.05, 0.011), "M_Rubber", (sx * 0.23, 0, 0.295), (0, 0, 90), uvs=2)
    # top plate with terminals + status light
    A.add(box(0.40, 0.22, 0.02, 0.006, base=True), "M_DarkMetal", (0, 0, 0.28), uvs=2)
    for y, m in ((-0.06, "M_PaintOrange"), (0.06, "M_Steel")):
        A.add(cyl(0.022, 0.035, 10, bevel=0.004), m, (-0.10, y, 0.30), uvs=3)
        A.add(cyl(0.012, 0.05, 8), "M_Steel", (-0.10, y, 0.30), uvs=3)
    A.add(box(0.12, 0.05, 0.008, 0.002, base=True), "M_Screen", (0.07, -0.05, 0.30))
    A.add(box(0.10, 0.03, 0.006, base=True), "M_Hazard", (0.07, 0.06, 0.30), uvs=1.5)
    # main connector on +X face
    A.add(cyl(0.05, 0.04, 14, bevel=0.006), "M_DarkMetal", (0.25, 0, 0.15), (0, 90, 0), uvs=3)
    A.add(ring(0.04, 0.03, 0.025, 14), "M_Steel", (0.285, 0, 0.15), (0, 90, 0), uvs=3)
    for a in range(4):
        an = math.radians(45 + a * 90)
        A.add(cyl(0.006, 0.03, 6), "M_Steel", (0.285, 0.016 * math.cos(an), 0.15 + 0.016 * math.sin(an)), (0, 90, 0), uvs=3)
    # feet
    for sx in (-1, 1):
        A.add(box(0.05, 0.28, 0.04, 0.008, base=True), "M_Rubber", (sx * 0.15, 0, 0))
    A.finish()


@asset("Props")
def SM_DrillControl(A):
    # 0.45 (X) x 0.35 (Y) x 0.25 (Z) + antenna
    A.add(box(0.45, 0.35, 0.17, 0.02, base=True), "M_PaintGrey", (0, 0, 0.0), uvs=2)
    # sloped top panel
    top = prism([(-0.215, 0.0), (0.215, 0.0), (0.215, 0.035), (-0.215, 0.075)], 0.33, 0.006)
    A.add(top, "M_DarkMetal", (0, 0, 0.17), uvs=2)
    sl = math.degrees(math.atan2(0.04, 0.43))
    # bumpers
    for sx in (-1, 1):
        for sy in (-1, 1):
            A.add(box(0.05, 0.05, 0.19, 0.012, base=True), "M_PaintOrange", (sx * 0.21, sy * 0.16, 0), uvs=2)
    # screen
    scr = box(0.15, 0.11, 0.006, 0.0).fit_uv()
    A.add(scr, "M_Screen", (-0.11, 0.07, 0.239), (0, sl, 0))
    A.add(box(0.17, 0.13, 0.006, 0.002), "M_DarkMetal", (-0.11, 0.07, 0.2345), (0, sl, 0), uvs=3)
    # guarded buttons (3) + guard bars
    for i, m in enumerate(("M_PaintOrange", "M_PaintWhite", "M_Hazard")):
        x = 0.02 + i * 0.065
        z = 0.245 - (x + 0.215) * 0.04 / 0.43
        A.add(cyl(0.02, 0.022, 10, bevel=0.004), m, (x, 0.08, z - 0.004), (0, sl, 0), uvs=3)
        A.add(ring(0.027, 0.022, 0.012, 10), "M_Steel", (x, 0.08, z - 0.004), (0, sl, 0), uvs=3)
    A.add(pipe([(0.0, 0.03, 0.212), (0.0, 0.03, 0.262), (0.17, 0.03, 0.247), (0.17, 0.03, 0.197)], 0.005, 0.02, 6), "M_Steel", uvs=3)
    A.add(pipe([(0.0, 0.13, 0.212), (0.0, 0.13, 0.262), (0.17, 0.13, 0.247), (0.17, 0.13, 0.197)], 0.005, 0.02, 6), "M_Steel", uvs=3)
    # big dial + key switch
    A.add(cyl(0.035, 0.02, 14, bevel=0.004), "M_Steel", (-0.12, -0.08, 0.232), (0, sl, 0), uvs=3)
    A.add(box(0.012, 0.06, 0.016, 0.003), "M_PaintOrange", (-0.12, -0.08, 0.258), (0, sl, 30), uvs=3)
    for i in range(4):
        A.add(box(0.02, 0.03, 0.012, 0.003), "M_PaintWhite", (0.01 + i * 0.045, -0.08, 0.232 - i * 0.004), (0, sl, 0), uvs=3)
    A.add(box(0.19, 0.07, 0.004), "M_Hazard", (0.08, -0.08, 0.2205), (0, sl, 0), uvs=1.2)
    # antenna stub at rear-left corner
    A.add(cyl(0.018, 0.03, 10, bevel=0.003), "M_DarkMetal", (-0.17, -0.12, 0.235), uvs=3)
    A.add(cyl(0.007, 0.16, 8, r2=0.005), "M_Rubber", (-0.17, -0.12, 0.26), uvs=2)
    A.add(cyl(0.009, 0.02, 8), "M_PaintOrange", (-0.17, -0.12, 0.42), uvs=3)
    # carry handle on -Y side, cable from +X face coiling to ground
    A.add(handle_u(0.18, 0.04, 0.009), "M_Rubber", (0, -0.176, 0.11), (90, 0, 0), uvs=2)
    A.add(cyl(0.025, 0.03, 10, bevel=0.004), "M_DarkMetal", (0.225, -0.08, 0.07), (0, 90, 0), uvs=3)
    cab = [(0.25, -0.08, 0.07), (0.31, -0.08, 0.07), (0.33, -0.06, 0.012), (0.30, 0.04, 0.012), (0.34, 0.12, 0.012),
           (0.29, 0.17, 0.012), (0.25, 0.20, 0.012)]
    A.add(sweep(fillet(cab, 0.04, 4), r=0.011, segs=6), "M_Rubber", uvs=2)
    A.add(cyl(0.016, 0.05, 8, bevel=0.003), "M_Steel", (0.25, 0.20, 0.016), (0, 90, 150), uvs=3)
    for sx in (-1, 1):
        for sy in (-1, 1):
            A.add(cyl(0.02, 0.01, 8), "M_Rubber", (sx * 0.17, sy * 0.12, -0.0))
    A.finish()


if __name__ == "__main__":
    run(cli_names())
