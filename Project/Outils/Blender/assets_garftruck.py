"""GarfTruck concept 3 (brief 3.3, section 28): the cab fittings the Rodin shell does not have.
The shell (Docs/Art/Import/GarfTruck, SM_GarfTruck_Body) is hollow: flat floor at 1.475 m, back wall at x 0.21,
a flat front wall at x ~2.00 up to the windscreen (z 2.05), sides at |y| 0.85, roof at 2.73.
SM_GarfTruck_Cab: dashboard, instruments, two seats, console. Same frame as the body (ground under the vehicle centre).
SM_GarfTruck_Steer: the steering wheel alone, in its hub's frame, the column along +X; AMJTruck turns it about X.

Usage: blender --background --python assets_garftruck.py [-- SM_GarfTruck_Cab SM_GarfTruck_Steer]"""
import math, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mjlib
from mjlib import asset, box, cyl, torus, sweep, prism, Vector

FLOOR = 1.475          # cab floor of the shell
FRONT = 2.00           # the shell's front wall, under the windscreen
W = 0.84               # inner half width
DRIVER_Y = 0.5         # Blender +Y = Unreal -Y: the driver sits on the left, as before
SEAT_X = (0.60, 1.10)  # seat cushion, front to back of the old truck's, moved 45 cm back with the dashboard
HUB = (1.31, DRIVER_Y, FLOOR + 0.52)   # steering hub; the column leans 32 degrees up toward the driver
COLUMN_PITCH = 32.0


def boxat(x0, x1, y0, y1, z0, z1, bevel=0.0):
    return box(x1 - x0, y1 - y0, z1 - z0, bevel).tf(loc=((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2))


@asset("Vehicles")
def SM_GarfTruck_Cab(A):
    f = FLOOR
    # dashboard: a deep shelf against the front wall, its top just under the windscreen's lower edge
    A.add(prism([(FRONT - 0.48, f + 0.0), (FRONT + 0.02, f + 0.0), (FRONT + 0.02, f + 0.56), (FRONT - 0.14, f + 0.58),
                 (FRONT - 0.42, f + 0.56), (FRONT - 0.48, f + 0.50)], 2 * W, 0.01), "M_DarkMetal")
    A.add(boxat(FRONT - 0.40, FRONT + 0.0, -W, W, f + 0.575, f + 0.59, 0.004), "M_Padding")           # top pad
    # driver's instruments, and the middle screen
    A.add(boxat(FRONT - 0.50, FRONT - 0.36, DRIVER_Y - 0.22, DRIVER_Y + 0.22, f + 0.56, f + 0.66, 0.02), "M_DarkMetal")
    A.add(box(0.01, 0.30, 0.07, 0.003).tf(rot=(0, -20, 0)), "M_Screen", (FRONT - 0.512, DRIVER_Y, f + 0.61))
    A.add(box(0.01, 0.34, 0.20, 0.003).tf(rot=(0, -25, 0)), "M_Screen", (FRONT - 0.485, 0.0, f + 0.40))
    for i in range(4):  # a row of switches
        A.add(box(0.03, 0.05, 0.03, 0.005), "M_PaintOrange" if i == 0 else "M_Steel", (FRONT - 0.46, -0.1 - 0.09 * i, f + 0.26))
    # the steering column, from the dashboard up to the hub (the wheel itself is SM_GarfTruck_Steer)
    hub = Vector(HUB)
    a = math.radians(COLUMN_PITCH)
    A.add(sweep([hub + Vector((0.06 * math.cos(a), 0, -0.06 * math.sin(a))), (FRONT - 0.42, DRIVER_Y, f + 0.30)], r=0.035, segs=10), "M_DarkMetal")
    # seats and the console between them
    for sy in (-1, 1):
        y = sy * 0.5
        x0, x1 = SEAT_X
        A.add(boxat(x0, x1, y - 0.25, y + 0.25, f, f + 0.18, 0.02), "M_DarkMetal")                 # frame
        A.add(boxat(x0, x1, y - 0.24, y + 0.24, f + 0.18, f + 0.30, 0.05), "M_CratePlastic")       # cushion
        A.add(box(0.12, 0.48, 0.72, 0.05).tf(rot=(0, -12, 0)), "M_CratePlastic", (x0 - 0.03, y, f + 0.68))  # back
        A.add(box(0.10, 0.28, 0.18, 0.04).tf(rot=(0, -12, 0)), "M_CratePlastic", (x0 - 0.11, y, f + 1.09))  # head rest
    A.add(boxat(0.65, 1.45, -0.17, 0.17, f, f + 0.26, 0.03), "M_PaintGrey")                        # console
    A.add(boxat(0.67, 1.43, -0.15, 0.15, f + 0.26, f + 0.28, 0.01), "M_Padding")
    A.finish(views=[{"dir": (-1.0, 0.6, 0.7)}])


@asset("Vehicles")
def SM_GarfTruck_Steer(A):
    # In the hub's frame: the wheel in the YZ plane, the column along +X (toward the dashboard).
    A.add(torus(0.165, 0.02, 40, 10).tf(rot=(0, 90, 0)), "M_DarkMetal")
    for k in range(3):
        a = math.radians(90 + 120 * k)
        A.add(sweep([(0, 0, 0), (0, 0.15 * math.cos(a), 0.15 * math.sin(a))], r=0.015, segs=6), "M_DarkMetal")
    A.add(cyl(0.05, 0.05, 12, base=False).tf(rot=(0, 90, 0)), "M_DarkMetal")
    A.add(box(0.02, 0.03, 0.03, 0.005), "M_PaintOrange", (-0.02, 0.0, 0.15))   # a mark at the top: the eye sees it turn
    A.finish(views=[{"dir": (-1.0, 0.3, 0.2)}])


if __name__ == "__main__":
    mjlib.run(mjlib.cli_names() or ["SM_GarfTruck_Cab", "SM_GarfTruck_Steer"])
