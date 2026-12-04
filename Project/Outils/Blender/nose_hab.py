# R2 (brief 3.35): Elias's home is the ejected nose of the rocket. Builds nose_ejected_hab.fbx next to the Rodin
# original (left untouched): scaled so the inside matches the old capsule (radius ~1.8 m), door cut where the modelled
# door is, floor, inner liner (normals in, its own material), door jambs, an entry ramp. The Rodin UVs stay on the hull.
# Run: blender -b --factory-startup --python Project/Outils/Blender/nose_hab.py
import bpy, bmesh, math, os, json
from mathutils import Vector, Matrix
from mathutils.bvhtree import BVHTree

SRC = r"C:\MarsLFG\Docs\Art\Import\Rockets\nose_ejected\nose_ejected.fbx"
DST = r"C:\MarsLFG\Docs\Art\Import\Rockets\nose_ejected\nose_ejected_hab.fbx"
SCALE = 3.6        # Rodin export is 1.9 m tall; x3.6 gives an inside radius of ~1.8 m at standing height
FLOOR = 1.00       # m, the sill of the modelled door (0.28 m on the Rodin model)
DOOR_W, DOOR_H = 1.05, 2.05
LINER_GAP = 0.10   # liner this far inside the hull
NA = 48            # angles around

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=SRC)
hull = [o for o in bpy.context.scene.objects if o.type == "MESH"][0]
# The modelled door faces -Y in the export: turn it to +X (the capsule's forward, where the hatch sits).
hull.matrix_world = Matrix.Rotation(math.radians(90), 4, "Z") @ Matrix.Scale(SCALE, 4) @ hull.matrix_world
bpy.context.view_layer.objects.active = hull
hull.select_set(True)
bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
me = hull.data
top = max(v.co.z for v in me.vertices)
bm0 = bmesh.new(); bm0.from_mesh(me); bvh = BVHTree.FromBMesh(bm0)

def hull_r(z, a):
    o = Vector((0, 0, z)); d = Vector((math.cos(a), math.sin(a), 0))
    hit = bvh.ray_cast(o, d, 6.0)
    return hit[3] if hit[0] is not None else None

ZS = []
z = FLOOR
while z < top - 0.15:
    ZS.append(z); z += 0.2
R = []
for z in ZS:
    row = [hull_r(z, 2 * math.pi * i / NA) for i in range(NA)]
    good = [r for r in row if r]
    med = sorted(good)[len(good) // 2] if good else 0.3
    # holes (portholes, gaps) and spikes (legs, fittings): clamp to the ring median
    # holes (portholes, gaps) and outward spikes are clamped to the ring median; inward the liner follows the hull itself, or a
    # dent of the hull comes through the liner (R2 v1: the black patch over the bunk)
    row = [min(max(r, med * 0.5), med * 1.1) if r else med for r in row]
    R.append(row)
# stop where the cone gets too narrow to stand in
keep = [i for i, z in enumerate(ZS) if min(R[i]) - LINER_GAP > 0.35]
ZS = [ZS[i] for i in keep]; R = [R[i] for i in keep]
half = math.asin(min(0.95, (DOOR_W / 2) / (min(R[0]) - LINER_GAP)))
print("HAB top=%.2f rings=%d floorR=%.2f..%.2f ceiling=%.2f doorHalfDeg=%.1f" % (top, len(ZS), min(R[0]), max(R[0]), ZS[-1], math.degrees(half)))

def in_door(a, z):
    a = (a + math.pi) % (2 * math.pi) - math.pi
    return abs(a) < half and z < FLOOR + DOOR_H

# --- door: the hull faces in the doorway wedge are removed (the Rodin hull is not manifold: no boolean)
bmh = bmesh.new(); bmh.from_mesh(hull.data)
gone = []
for f in bmh.faces:
    c = f.calc_center_median()
    if c.z > FLOOR - 0.02 and c.z < FLOOR + DOOR_H and Vector((c.x, c.y)).length > 0.8 and in_door(math.atan2(c.y, c.x), c.z):
        gone.append(f)
before = len(bmh.faces)
bmesh.ops.delete(bmh, geom=gone, context="FACES")
bmh.to_mesh(hull.data); bmh.free()
print("HAB door faces %d -> %d" % (before, len(hull.data.polygons)))
def new_obj(name, bmx, mat):
    m = bpy.data.meshes.new(name); bmx.to_mesh(m)
    o = bpy.data.objects.new(name, m); bpy.context.scene.collection.objects.link(o)
    mt = bpy.data.materials.get(mat) or bpy.data.materials.new(mat); o.data.materials.append(mt)
    return o

# --- liner: rings following the hull, normals toward the axis, door left open
bl = bmesh.new()
grid = [[bl.verts.new(((R[j][i] - LINER_GAP) * math.cos(2 * math.pi * i / NA), (R[j][i] - LINER_GAP) * math.sin(2 * math.pi * i / NA), ZS[j])) for i in range(NA)] for j in range(len(ZS))]
for j in range(len(ZS) - 1):
    for i in range(NA):
        a0, a1 = 2 * math.pi * i / NA, 2 * math.pi * (i + 1) / NA
        if in_door((a0 + a1) / 2, (ZS[j] + ZS[j + 1]) / 2):
            continue
        i1 = (i + 1) % NA
        bl.faces.new((grid[j][i], grid[j + 1][i], grid[j + 1][i1], grid[j][i1]))  # inward
capc = bl.verts.new((0, 0, ZS[-1] + 0.12))
for i in range(NA):
    bl.faces.new((grid[-1][i], capc, grid[-1][(i + 1) % NA]))
# jambs and lintel: from the liner out through the hull
def ring_r(a, z):
    j = min(range(len(ZS)), key=lambda k: abs(ZS[k] - z)); i = int(round(((a % (2 * math.pi)) / (2 * math.pi)) * NA)) % NA
    return R[j][i]
for s in (-1, 1):
    a = s * half
    zs = [FLOOR + k * DOOR_H / 6 for k in range(7)]
    vin = [bl.verts.new(((ring_r(a, z) - LINER_GAP) * math.cos(a), (ring_r(a, z) - LINER_GAP) * math.sin(a), z)) for z in zs]
    vout = [bl.verts.new(((ring_r(a, z) + 0.06) * math.cos(a), (ring_r(a, z) + 0.06) * math.sin(a), z)) for z in zs]
    for k in range(6):
        q = (vin[k], vout[k], vout[k + 1], vin[k + 1])
        bl.faces.new(q if s < 0 else tuple(reversed(q)))
zt = FLOOR + DOOR_H
la = [(-half + 2 * half * k / 6) for k in range(7)]
lin = [bl.verts.new(((ring_r(a, zt) - LINER_GAP) * math.cos(a), (ring_r(a, zt) - LINER_GAP) * math.sin(a), zt)) for a in la]
lout = [bl.verts.new(((ring_r(a, zt) + 0.06) * math.cos(a), (ring_r(a, zt) + 0.06) * math.sin(a), zt)) for a in la]
for k in range(6):
    bl.faces.new((lin[k], lin[k + 1], lout[k + 1], lout[k]))
bmesh.ops.remove_doubles(bl, verts=bl.verts, dist=0.001)
liner = new_obj("liner", bl, "hab_liner")

# --- floor: follows the liner foot, out to the hull in the doorway (the sill)
bf = bmesh.new()
c = bf.verts.new((0, 0, FLOOR))
ring = []
for i in range(NA):
    a = 2 * math.pi * i / NA
    r = (R[0][i] + 0.06) if in_door(a, FLOOR + 0.1) else (R[0][i] - LINER_GAP + 0.01)
    ring.append(bf.verts.new((r * math.cos(a), r * math.sin(a), FLOOR)))
for i in range(NA):
    bf.faces.new((c, ring[i], ring[(i + 1) % NA]))
floor = new_obj("floor", bf, "hab_floor")

# --- entry ramp: from the sill down to the sand, 30 degrees, 1.0 m wide, 6 cm thick
br = bmesh.new()
x0 = min(R[0]) + 0.02 if False else ring_r(0.0, FLOOR) + 0.05
run = FLOOR / math.tan(math.radians(30))
w = DOOR_W / 2 - 0.02
bmesh.ops.create_cube(br, size=1.0)
for v in br.verts:
    x, y, zz = v.co
    t = x + 0.5   # 0 at the sill, 1 at the sand
    v.co = Vector((x0 + t * run, y * 2 * w, FLOOR * (1 - t) + (zz - 0.5) * 0.06))
ramp = new_obj("ramp", br, "hab_ramp")

# --- R2 v2: the family photo, the Earth poster and two opened cans (they were SM_CabinLife, built for the old drum).
# The pictures are laid on the liner itself, 8 mm off it, so they follow the nose's wall wherever it bends.
def liner_r(z, a):
    fz = min(max((z - ZS[0]) / (ZS[1] - ZS[0]), 0.0), len(ZS) - 1.001)
    j = int(fz); tz = fz - j
    fa = ((a % (2 * math.pi)) / (2 * math.pi)) * NA
    i = int(fa) % NA; ta = fa - int(fa); i1 = (i + 1) % NA
    r0 = R[j][i] * (1 - ta) + R[j][i1] * ta
    r1 = R[j + 1][i] * (1 - ta) + R[j + 1][i1] * ta
    return r0 * (1 - tz) + r1 * tz - LINER_GAP

def wall_picture(name, mat, w, h, at_deg, zc, nu=10, nv=6, off=0.008):
    bp = bmesh.new(); uv = bp.loops.layers.uv.new("UVMap")
    a0 = math.radians(at_deg)
    span = w / liner_r(zc, a0)
    V = []
    for jv in range(nv + 1):
        z = zc - h / 2 + h * jv / nv
        row = []
        for iu in range(nu + 1):
            a = a0 + span / 2 - span * iu / nu   # left to right as seen from the centre
            r = liner_r(z, a) - off
            row.append(bp.verts.new((r * math.cos(a), r * math.sin(a), z)))
        V.append(row)
    for jv in range(nv):
        for iu in range(nu):
            f = bp.faces.new((V[jv][iu], V[jv][iu + 1], V[jv + 1][iu + 1], V[jv + 1][iu]))
            for lp, (du, dv) in zip(f.loops, ((0, 0), (1, 0), (1, 1), (0, 1))):
                lp[uv].uv = ((iu + du) / nu, (jv + dv) / nv)
    bmesh.ops.recalc_face_normals(bp, faces=bp.faces)
    # face the axis
    f0 = bp.faces[0]; c = f0.calc_center_median()
    if f0.normal.dot(Vector((-c.x, -c.y, 0))) < 0:
        bmesh.ops.reverse_faces(bp, faces=bp.faces)
        for f in bp.faces:
            for lp in f.loops:
                pass
    return new_obj(name, bp, mat)

# Elias wakes facing local -Y in UE, that is +Y here (the FBX mirrors Y): the photo is there at eye level.
photo = wall_picture("photo", "hab_photo", 0.24, 0.16, 75, FLOOR + 1.55, nu=4, nv=3)
poster = wall_picture("poster", "hab_poster", 0.58, 0.87, 125, FLOOR + 1.45)
# Two opened cans on the floor by the wall under the photo.
bc = bmesh.new()
for (cx, cy) in ((0.30, 1.30), (0.42, 1.22)):
    bmesh.ops.create_cone(bc, cap_ends=True, segments=16, radius1=0.041, radius2=0.041, depth=0.11,
                          matrix=Matrix.Translation((cx, cy, FLOOR + 0.055)))
cans = new_obj("cans", bc, "hab_can")
deco = [photo, poster, cans]
# Check the bunk and chair corners (Site.json, UE frame: Blender y = -UE y) stand inside the liner.
for nm, (ux, uy) in (('bunk', (-1.40, 1.0)), ('bunk', (-1.40, -1.0)), ('bunk', (-0.50, 1.0)), ('bunk', (-0.50, -1.0)), ('chair', (0.58, 1.36)), ('chair', (0.02, 0.85))):
    bx, by = ux, -uy; a = math.atan2(by, bx)
    print('HABCHK %s at (%.2f, %.2f) r=%.2f liner=%.2f (z+0.5) %.2f (z+1.0)' % (nm, ux, uy, math.hypot(bx, by), liner_r(FLOOR + 0.5, a), liner_r(FLOOR + 1.0, a)))
for o in (liner, floor, ramp, cans):
    bpy.ops.object.select_all(action="DESELECT"); o.select_set(True); bpy.context.view_layer.objects.active = o
    bpy.ops.object.mode_set(mode="EDIT"); bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.uv.cube_project(cube_size=1.0)
    bpy.ops.object.mode_set(mode="OBJECT")
bpy.ops.object.select_all(action="DESELECT")
for o in [hull, liner, floor, ramp] + deco:
    o.select_set(True)
bpy.context.view_layer.objects.active = hull
bpy.ops.object.join()
hull.name = "SM_NoseEjected"
# The UE asset /Game/Site/Meshes/SM_NoseEjected keeps the x2 import scale of the first Rodin import (Interchange reuses it on
# every reimport, the pipeline option does not change it): the FBX is written at half size, baked in the vertices, so the
# asset lands at true size (6.8 m tall).
hull.scale = (0.5, 0.5, 0.5); bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
bpy.ops.export_scene.fbx(filepath=DST, use_selection=True, apply_unit_scale=True, mesh_smooth_type="FACE", path_mode="STRIP", axis_forward="-Z", axis_up="Y")
info = {"floor": FLOOR, "doorR": ring_r(0.0, FLOOR), "doorHalfDeg": math.degrees(half), "linerMinR": min(min(r) for r in R) - LINER_GAP,
        "linerR_floor": min(R[0]) - LINER_GAP, "ceiling": ZS[-1], "top": top, "rampEnd": x0 + run}
print("HABINFO " + json.dumps(info))





