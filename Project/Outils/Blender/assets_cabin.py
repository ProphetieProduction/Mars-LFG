"""MegaJam2026: SM_CabinLife - 33 days of living in the capsule (brief 3.2, point 3).

One mesh in the capsule's own frame (same origin and axes as SM_Capsule: floor z=0.25, doorway +X, porthole +Y),
placed in Site.json as a child of the capsule at its origin. Pinned beside the porthole: the family photo; on the lockers
under it, two opened cans, a fork in one. On the wall between the porthole and the couch: the
Earth poster. The two pictures come from Prophete (Docs/Art/Cabin/); their textures are written here, scaled down.
"""
import math, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bpy
import numpy as np
from mjlib import *
import mjtex

ART = os.path.join(ROOT, "Docs", "Art", "Cabin")
FLOOR = 0.25
LOCKER_TOP = FLOOR + 0.66
KI = 0.36 / 2.22

MATS.update({
    "M_FamilyPhoto": ("T_FamilyPhoto", 1.0, {}),
    "M_EarthPoster": ("T_EarthPoster", 1.0, {}),
})


def r_in(z):
    return 1.66 - (z - 0.25) * KI


def picture_textures(tex, src, width, rough):
    """<tex>_BC from a picture of Docs/Art/Cabin (scaled to `width` px), a flat normal map, a matte ORM."""
    im = bpy.data.images.load(os.path.join(ART, src))
    w, h = im.size
    height = int(round(width * h / w))
    im.scale(width, height)
    px = np.array(im.pixels[:], dtype=np.float32).reshape(height, width, 4)[::-1, :, :3]
    bpy.data.images.remove(im)
    mjtex.write_png(os.path.join(TEX_DIR, tex + "_BC.png"), px)
    n = np.zeros((8, 8, 3), np.float32); n[:, :, 0] = 0.5; n[:, :, 1] = 0.5; n[:, :, 2] = 1.0
    mjtex.write_png(os.path.join(TEX_DIR, tex + "_N.png"), n)
    orm = np.zeros((8, 8, 3), np.float32); orm[:, :, 0] = 1.0; orm[:, :, 1] = rough
    mjtex.write_png(os.path.join(TEX_DIR, tex + "_ORM.png"), orm)


def picture(A, mat, w, h, at_angle, r, z, tilt, frame=None):
    """A flat picture w x h (m), readable from the capsule's centre, standing at angle `at_angle` (degrees from +X)
    and radius r, centre height z; `tilt` leans its top outward (+) or inward (-). Built thin along local X with
    its readable side toward local -X, then turned to face the centre."""
    a = math.radians(at_angle)
    loc = (r * math.cos(a), r * math.sin(a), z)
    rot = (0, tilt, at_angle)
    A.add(box(0.002, w, h).fit_uv().tf(scale=(1, -1, 1)), mat, loc, rot)  # mirrored geometry, same UVs: reads the right way
    if frame:
        A.add(box(0.006, w + 2 * frame[0], h + 2 * frame[0], 0.002).tf(loc=(0.004, 0, 0)), frame[1], loc, rot)


def curved_picture(A, mat, w, h, at_angle, R, z, tilt, gap=0.004, cuts=12):
    """A picture laid on the wall (brief 3.35, P1.14): same as picture(), but bent to follow the cabin's round wall of
    radius R at its height, so the edges do not sink into the wall or stand off it. Its face sits `gap` m in front of
    the wall all over (a flat sheet touches at the middle only: the wider it is, the more the edges miss)."""
    a = math.radians(at_angle)
    rc = R - gap  # the sheet's centre line
    loc = (rc * math.cos(a), rc * math.sin(a), z)
    rot = (0, tilt, at_angle)
    g = box(0.002, w, h).subdiv(cuts).fit_uv()
    g.deform(lambda p: (p.x + (math.sqrt(R * R - p.y * p.y) - R), p.y, p.z))
    A.add(g.tf(scale=(1, -1, 1)), mat, loc, rot)


def can(A, x, y, z, fork=False, lid_angle=0.0):
    """An opened food can (8 cm across, 11 cm tall), plain orange label, no brand. Lid bent up on its hinge."""
    p = [(0, 0), (0.038, 0), (0.041, 0.004), (0.041, 0.106), (0.039, 0.11), (0.036, 0.108), (0.036, 0.03), (0, 0.03)]
    A.add(lathe(p, 20, closed=False), "M_Steel", (x, y, z), uvs=3)
    A.add(ring(0.0418, 0.0405, 0.07, 20), "M_PaintOrange", (x, y, z + 0.02), uvs=2)
    A.add(cyl(0.035, 0.006, 16), "M_Scorched", (x, y, z + 0.03))  # what is left at the bottom
    la = math.radians(lid_angle)
    hx, hy = x + 0.038 * math.cos(la), y + 0.038 * math.sin(la)
    lid = cyl(0.036, 0.0015, 16).tf(loc=(-0.036, 0, 0)).tf(rot=(0, 105, 0)).tf(rot=(0, 0, lid_angle))
    A.add(lid, "M_Steel", (hx, hy, z + 0.11), uvs=3)
    if fork:
        # Handle out of the can, tines in it, leaning on the rim.
        g = box(0.003, 0.013, 0.17, 0.001, base=True).tf(rot=(0, 22, 0)).tf(rot=(0, 0, lid_angle + 180))
        A.add(g, "M_Steel", (x + 0.012 * math.cos(la), y + 0.012 * math.sin(la), z + 0.035), uvs=4)


@asset("Places")
def SM_CabinLife(A):
    picture_textures("T_FamilyPhoto", "family_photo.png", 512, 0.45)
    picture_textures("T_EarthPoster", "earth_poster.png", 1024, 0.8)  # 1024 wide: the poster is bigger now
    # The family photo, in a thin dark frame, pinned to the wall at eye level just right of the porthole: it is in
    # view from the first seconds (Elias wakes facing the porthole).
    zp = 1.62
    picture(A, "M_FamilyPhoto", 0.20, 0.135, 64, r_in(zp) - 0.014, zp, -math.degrees(math.atan(KI)), frame=(0.008, "M_DarkMetal"))
    A.add(cyl(0.006, 0.006, 8).tf(rot=(0, 90, 0)), "M_PaintOrange", (r_in(zp + 0.06) - 0.024) * np.array([math.cos(math.radians(64)), math.sin(math.radians(64)), 0]) + np.array([0, 0, zp + 0.06]))  # the pin
    # The Earth poster, on the wall between the porthole and the couch.
    # Brief 3.35, P1.14: 0.58 x 0.87 m (it was 0.40 x 0.60), curved to the wall, 4 mm off it.
    zc = 1.58
    curved_picture(A, "M_EarthPoster", 0.58, 0.87, 140, r_in(zc), zc, -math.degrees(math.atan(KI)))
    # Two opened cans on the lockers, a fork in one.
    can(A, -0.24, 1.33, LOCKER_TOP, fork=True, lid_angle=100)
    can(A, -0.40, 1.27, LOCKER_TOP, lid_angle=60)
    A.finish(views=[{"pos": (0.3, 0.0, 1.6), "target": (-0.3, 1.3, 1.1), "lens": 18}, {"dir": (-0.2, -1.0, 0.4)}])


if __name__ == "__main__":
    run(cli_names())
