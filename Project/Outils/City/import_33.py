# Pass 3.3 imports (sections 42, 38a, 41), run inside the open editor:
#   py "<Project>/Outils/City/import_33.py" drill|cabin|rocks|solarkit
# or from the MCP Python tool: import_33.run("drill").
# Sources are the drop folders under Docs/Art/Import (never copied into Content by hand).
# Each model keeps its textures and its material instance in its own folder under /Game/Site/...; the meshes the
# game loads by name go to /Game/Site/Meshes/<name> (AMJGameMode::FindMesh), replacing an older mesh of the same name.
# Materials: one instance of the glTF opaque material per texture set (base colour, normal, ORM packed as glTF
# metallic-roughness: G = roughness, B = metal). Nanite on everywhere.
import os
import sys
import unreal

PROJECT = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
IMPORT = os.path.normpath(os.path.join(PROJECT, "..", "Docs", "Art", "Import"))
MESHES = "/Game/Site/Meshes/"
GLTF_PARENT = "/InterchangeAssets/gltf/MaterialInstances/MI_Default_Opaque_DS.MI_Default_Opaque_DS"

tools = unreal.AssetToolsHelpers.get_asset_tools()
eal = unreal.EditorAssetLibrary
reg = unreal.AssetRegistryHelpers.get_asset_registry()


def log(msg):
    unreal.log("[MJ 3.3 import] " + msg)


def import_files(paths, folder):
    tasks = []
    for p in paths:
        t = unreal.AssetImportTask()
        t.filename = p
        t.destination_path = folder
        t.automated = True
        t.replace_existing = True
        t.save = False
        tasks.append(t)
    tools.import_asset_tasks(tasks)


def assets_in(folder, cls):
    return [str(a.package_name) for a in reg.get_assets_by_path(folder, recursive=True)
            if str(a.asset_class_path.asset_name) == cls]


def texture(path, folder, kind):
    """kind: 'color', 'normal' or 'mask'. Large non-square-of-two maps are stretched to a power of two and capped at 4K
    so they get mips and stream."""
    name = os.path.splitext(os.path.basename(path))[0]
    import_files([path], folder)
    tex = unreal.load_asset(folder + "/" + name)
    if kind == "normal":
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
        tex.set_editor_property("srgb", False)
    elif kind == "mask":
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_MASKS)
        tex.set_editor_property("srgb", False)
    tex.set_editor_property("power_of_two_mode", unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)
    tex.set_editor_property("max_texture_size", 4096)
    return tex


def material(name, folder, base, normal=None, orm=None, metal=None, rough=None):
    path = folder + "/" + name
    if eal.does_asset_exist(path):
        mi = unreal.load_asset(path)
    else:
        mi = tools.create_asset(name, folder, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    mel = unreal.MaterialEditingLibrary
    mel.set_material_instance_parent(mi, unreal.load_asset(GLTF_PARENT))
    mel.set_material_instance_texture_parameter_value(mi, "BaseColorTexture", base)
    if normal:
        mel.set_material_instance_texture_parameter_value(mi, "NormalTexture", normal)
    if orm:
        mel.set_material_instance_texture_parameter_value(mi, "MetallicRoughnessTexture", orm)
    if metal is not None:
        mel.set_material_instance_scalar_parameter_value(mi, "MetallicFactor", metal)
    if rough is not None:
        mel.set_material_instance_scalar_parameter_value(mi, "RoughnessFactor", rough)
    mel.update_material_instance(mi)
    return mi


def install(source, name, mi=None, collision="box"):
    """Moves an imported mesh to /Game/Site/Meshes/<name> (replacing the old one), one material, Nanite, collision:
    'box' = one simple box, 'hull' = simple convex hulls, 'complex' = complex as simple (hollow places), None = none."""
    mesh = unreal.load_asset(source)
    if mi is not None:
        for i in range(len(mesh.static_materials)):
            mesh.set_material(i, mi)
    nanite = mesh.get_editor_property("nanite_settings")
    nanite.enabled = True
    mesh.set_editor_property("nanite_settings", nanite)
    sml = unreal.EditorStaticMeshLibrary
    sml.remove_collisions(mesh)
    body = mesh.get_editor_property("body_setup")
    if collision == "complex":
        body.set_editor_property("collision_trace_flag", unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    else:
        body.set_editor_property("collision_trace_flag", unreal.CollisionTraceFlag.CTF_USE_DEFAULT)
        if collision == "box":
            sml.add_simple_collisions(mesh, unreal.ScriptingCollisionShapeType.BOX)
        elif collision == "hull":
            sml.set_convex_decomposition_collisions(mesh, 4, 12, 100000)
    target = MESHES + name
    if source != target:
        if eal.does_asset_exist(target):
            eal.delete_asset(target)
        eal.rename_asset(source, target)
    eal.save_asset(target)
    box = unreal.load_asset(target).get_bounding_box()
    log("%s  min=(%.0f, %.0f, %.0f) max=(%.0f, %.0f, %.0f)" % (name, box.min.x, box.min.y, box.min.z, box.max.x, box.max.y, box.max.z))
    return target


def imported_mesh(folder, name):
    """The mesh an import just made in folder: the importer may add a number to its name (SM_Rock_A1) when a mesh
    of the same name is already loaded elsewhere."""
    meshes = [m for m in assets_in(folder, "StaticMesh") if m.split("/")[-1].startswith(name)]
    if not meshes:
        raise RuntimeError("no mesh %s in %s" % (name, folder))
    return meshes[0]


def drop_folder(folder):
    if eal.does_directory_exist(folder):
        eal.delete_directory(folder)


# ------------------------------------------------------------------------------------------- section 42: drill
def drill():
    src = os.path.join(IMPORT, "City", "Drill")
    folder = "/Game/Site/City/Drill"
    import_files([os.path.join(src, n + ".fbx") for n in ("SM_DrillBase", "SM_DrillHead")], folder)
    tex = os.path.join(IMPORT, "Drill", "textures")
    base = texture(os.path.join(tex, "texture_diffuse.png"), folder, "color")
    normal = texture(os.path.join(tex, "texture_normal.png"), folder, "normal")
    mr = texture(os.path.join(tex, "texture_metallic-texture_roughness.png"), folder, "mask")
    mi = material("MI_Drill", folder, base, normal, mr)
    for old in assets_in(folder, "MaterialInstanceConstant"):
        if not old.endswith("/MI_Drill"):
            eal.delete_asset(old)
    install(folder + "/SM_DrillBase", "SM_DrillBase", mi, "hull")
    install(folder + "/SM_DrillHead", "SM_DrillHead", mi, None)
    eal.save_directory(folder, only_if_is_dirty=True, recursive=True)


# ------------------------------------------------------------------------------------------- section 42: cabin
CABIN_PARTS = {  # part: (texture set, collision)
    "SM_Cabin_Body": ("cabin", "complex"),
    "SM_Cabin_Liner": ("cabin", "complex"),
    "SM_Cabin_Door": ("cabin", "box"),
    "SM_Cabin_Glass": (None, None),
    "SM_Cabin_Bunk": ("bunk", "box"),
    "SM_Cabin_Chair": ("chair", "box"),
}


def cabin():
    src = os.path.join(IMPORT, "City", "Cabin")
    folder = "/Game/Site/City/Cabin"
    import_files([os.path.join(src, "fbx", n + ".fbx") for n in CABIN_PARTS], folder)
    mats = {}
    for set_ in ("cabin", "bunk", "chair"):
        t = os.path.join(src, "textures")
        mats[set_] = material("MI_Cabin_" + set_.capitalize(), folder,
                              texture(os.path.join(t, set_ + "_diffuse.jpg"), folder, "color"),
                              texture(os.path.join(t, set_ + "_normal.png"), folder, "normal"),
                              texture(os.path.join(t, set_ + "_orm.png"), folder, "mask"))
    glass = unreal.load_asset("/Game/Site/Shared/Materials/M_Glass")
    for name, (set_, coll) in CABIN_PARTS.items():
        install(folder + "/" + name, name, mats[set_] if set_ else glass, coll)
    for old in assets_in(folder, "MaterialInstanceConstant"):
        if not old.split("/")[-1].startswith("MI_Cabin_"):
            eal.delete_asset(old)
    eal.save_directory(folder, only_if_is_dirty=True, recursive=True)


# ------------------------------------------------------------------------------------------- section 38a: rocks
ROCKS_V2 = ("SM_Rock_A", "SM_Rock_C", "SM_Rock_Block", "SM_Rock_Boulder", "SM_Rock_Slab", "SM_Rock_Layered")
ROCKS_KEPT = ("SM_Rock_Pebble", "SM_Rock_Shard", "SM_Rock_Ventifact")


def rocks():
    v2 = os.path.join(IMPORT, "Rocks", "v2")
    for name in ROCKS_V2:
        folder = "/Game/Site/Rocks/" + name[3:]
        import_files([os.path.join(v2, name + ".fbx")], folder)
        t = os.path.join(v2, "textures")
        mi = material("MI_" + name[3:], folder,
                      texture(os.path.join(t, name + "_BC.jpg"), folder, "color"),
                      texture(os.path.join(t, name + "_N.jpg"), folder, "normal"),
                      texture(os.path.join(t, name + "_ORM.jpg"), folder, "mask"))
        for old in assets_in(folder, "MaterialInstanceConstant"):
            if not old.endswith("/MI_" + name[3:]):
                eal.delete_asset(old)
        install(imported_mesh(folder, name), name, mi, "hull")
        eal.save_directory(folder, only_if_is_dirty=True, recursive=True)
    for name in ROCKS_KEPT:
        folder = "/Game/Site/Rocks/" + name[3:]
        import_files([os.path.join(v2, "kept", name + ".glb")], folder)
        meshes = assets_in(folder, "StaticMesh")
        install(meshes[0], name, None, "hull")
        eal.save_directory(folder, only_if_is_dirty=True, recursive=True)


# ------------------------------------------------------------------------------------------- section 41: solar kit
KIT_PARTS = ("SM_SolarKit_Panel", "SM_SolarKit_Glass", "SM_SolarKit_Leg_L", "SM_SolarKit_Leg_R", "SM_SolarKit_Cable")


def solarkit():
    src = os.path.join(IMPORT, "SolarKit", "v1_parts")
    folder = "/Game/Site/SolarKit"
    import_files([os.path.join(src, n + ".fbx") for n in KIT_PARTS], folder)
    meshes = assets_in(folder, "StaticMesh")
    log("solar kit meshes: %s" % meshes)
    eal.save_directory(folder, only_if_is_dirty=True, recursive=True)


def run(what):
    {"drill": drill, "cabin": cabin, "rocks": rocks, "solarkit": solarkit}[what]()


if __name__ == "__main__" and len(sys.argv) > 1:
    run(sys.argv[1])
