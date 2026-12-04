"""MegaJam2026 - icons for the Comp and the object cards: each model rendered on a transparent background.
Usage: blender --background --python make_icons.py [-- SM_Name ...]
Reads the GLBs of Catalogue_GameJam, writes Project/Content/Data/Ui/I_<Name>.png (384 px, RGBA)."""
import bpy, os, sys, math
from mathutils import Vector

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
CAT = os.path.join(ROOT, "Catalogue_GameJam")
OUT = os.path.join(ROOT, "Project", "Content", "Data", "Ui")

# name -> extra parts mounted on it: (glb name, location)
ICONS = {
    "SM_Robot": [("SM_RobotArm", (0.15, 0, 1.05))],
    "SM_Truck": [], "SM_ReturnShip": [], "SM_Refinery": [], "SM_ToolKit": [], "SM_SupplyCrate": [], "SM_PowerCell": [],
    "SM_DrillControl": [], "SM_HelmetLamp": [], "SM_PortableKit": [], "SM_PortablePanel": [],
    "SM_Greenhouse": [], "SM_SolarArray": [], "SM_Quarters": [], "SM_ChargeStation": [],
    "SM_TunnelMachine": [("SM_TunnelCutter", (10.55, 0, 3.25))], "SM_DrillBase": [("SM_DrillHead", (0, 0, 5.6))], "SM_CargoShip": [],
}


def find(name):
    for folder in ("Places", "Vehicles", "Props"):
        path = os.path.join(CAT, folder, name + ".glb")
        if os.path.exists(path):
            return path
    return None


def load(name, loc=(0, 0, 0)):
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=find(name))
    new = [o for o in bpy.data.objects if o not in before]
    for o in new:
        if o.parent is None:
            o.location = Vector(o.location) + Vector(loc)
    return new


def render(name, parts):
    for o in list(bpy.data.objects):
        bpy.data.objects.remove(o)
    objs = load(name)
    for part, loc in parts:
        objs += load(part, loc)
    bpy.context.view_layer.update()
    pts = [o.matrix_world @ Vector(c) for o in objs if o.type == "MESH" for c in o.bound_box]
    mn = Vector((min(p.x for p in pts), min(p.y for p in pts), min(p.z for p in pts)))
    mx = Vector((max(p.x for p in pts), max(p.y for p in pts), max(p.z for p in pts)))
    centre = (mn + mx) / 2
    radius = (mx - mn).length / 2
    sc = bpy.context.scene
    for eng in ("BLENDER_EEVEE", "BLENDER_EEVEE_NEXT"):
        try:
            sc.render.engine = eng
            break
        except Exception:
            continue
    sc.render.resolution_x = sc.render.resolution_y = 384
    sc.render.film_transparent = True
    sc.render.image_settings.file_format = "PNG"
    sc.render.image_settings.color_mode = "RGBA"
    sc.render.image_settings.compression = 90
    try:
        sc.view_settings.view_transform = "Standard"
    except Exception:
        pass
    if sc.world is None:
        sc.world = bpy.data.worlds.new("W")
    sc.world.use_nodes = True
    bg = sc.world.node_tree.nodes.get("Background")
    if bg:
        bg.inputs[0].default_value = (0.75, 0.72, 0.7, 1)
        bg.inputs[1].default_value = 0.55
    for nm, energy, rot in (("key", 4.0, (48, 8, 205)), ("fill", 1.2, (60, 0, 20))):
        light = bpy.data.lights.new(nm, "SUN")
        light.energy = energy
        ob = bpy.data.objects.new(nm, light)
        sc.collection.objects.link(ob)
        ob.rotation_euler = [math.radians(a) for a in rot]
    cam = bpy.data.cameras.new("cam")
    co = bpy.data.objects.new("cam", cam)
    sc.collection.objects.link(co)
    sc.camera = co
    cam.lens = 70
    cam.clip_start = 0.01
    cam.clip_end = 5000
    d = Vector((1.0, -0.8, 0.45)).normalized()
    fov = 2 * math.atan(18.0 / cam.lens)
    co.location = centre + d * (radius / math.sin(fov / 2) * 1.02)
    co.rotation_euler = (centre - co.location).to_track_quat("-Z", "Y").to_euler()
    os.makedirs(OUT, exist_ok=True)
    sc.render.filepath = os.path.join(OUT, "I_" + name + ".png")
    bpy.ops.render.render(write_still=True)
    print("ICON", name, round(os.path.getsize(sc.render.filepath) / 1024), "KB")


names = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else list(ICONS.keys())
for n in names:
    if find(n):
        render(n, ICONS.get(n, []))
    else:
        print("ICON missing model", n)
