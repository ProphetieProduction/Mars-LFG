# Pass 3.35 imports (P7 + additions), run inside the open editor from the MCP Python tool:
#   import sys; sys.path.insert(0, "<Project>/Outils/City"); import import_335; import_335.run("props")
# Steps: props | rocks_fractured | rocks_update | all.  Sources stay in Docs/Art/Import (never copied by hand).
# Textures: 2048 max (pebble / ventifact 1024). One material instance per texture set.
# Rodin "texture_pbr.png" is already glTF-packed (G = roughness, B = metal), so it plugs in as MetallicRoughness.
import os
import unreal

PROJECT = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
IMPORT = os.path.normpath(os.path.join(PROJECT, "..", "Docs", "Art", "Import"))
MESHES = "/Game/Site/Meshes/"
GLTF_PARENT = "/InterchangeAssets/gltf/MaterialInstances/MI_Default_Opaque_DS.MI_Default_Opaque_DS"
MAXTEX = 2048

tools = unreal.AssetToolsHelpers.get_asset_tools()
eal = unreal.EditorAssetLibrary
reg = unreal.AssetRegistryHelpers.get_asset_registry()
mel = unreal.MaterialEditingLibrary


def log(msg):
    unreal.log("[MJ 3.35 import] " + msg)


def import_fbx(path, folder, scale=1.0):
    t = unreal.AssetImportTask()
    t.filename = path
    t.destination_path = folder
    t.automated = True
    t.replace_existing = True
    t.save = False
    ui = unreal.FbxImportUI()
    ui.set_editor_property("import_mesh", True)
    ui.set_editor_property("import_materials", False)
    ui.set_editor_property("import_textures", False)
    ui.set_editor_property("import_as_skeletal", False)
    ui.set_editor_property("automated_import_should_detect_type", False)
    ui.set_editor_property("mesh_type_to_import", unreal.FBXImportType.FBXIT_STATIC_MESH)
    d = ui.static_mesh_import_data
    d.set_editor_property("import_uniform_scale", scale)
    d.set_editor_property("combine_meshes", True)
    t.options = ui
    tools.import_asset_tasks([t])


def meshes_in(folder):
    return [str(a.package_name) for a in reg.get_assets_by_path(folder, recursive=True)
            if str(a.asset_class_path.asset_name) == "StaticMesh"]


def texture(path, folder, kind, name=None, maxsize=MAXTEX):
    name = name or os.path.splitext(os.path.basename(path))[0]
    t = unreal.AssetImportTask()
    t.filename = path
    t.destination_path = folder
    t.destination_name = name
    t.automated = True
    t.replace_existing = True
    t.save = False
    tools.import_asset_tasks([t])
    tex = unreal.load_asset(folder + "/" + name)
    if kind == "normal":
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
        tex.set_editor_property("srgb", False)
    elif kind == "mask":
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_MASKS)
        tex.set_editor_property("srgb", False)
    tex.set_editor_property("power_of_two_mode", unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)
    tex.set_editor_property("max_texture_size", maxsize)
    return tex


def material(name, folder, base, normal=None, orm=None, emissive=None, metal=None, rough=None):
    path = folder + "/" + name
    if eal.does_asset_exist(path):
        mi = unreal.load_asset(path)
    else:
        mi = tools.create_asset(name, folder, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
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


def install(source, name, mi, collision="hull"):
    """Moves an imported mesh to /Game/Site/Meshes/<name>, one material, Nanite, collision (box | hull | complex | None)."""
    mesh = unreal.load_asset(source)
    for i in range(len(mesh.static_materials)):
        mesh.set_material(i, mi)
    nanite = mesh.get_editor_property("nanite_settings")
    nanite.enabled = True
    mesh.set_editor_property("nanite_settings", nanite)
    sml = unreal.EditorStaticMeshLibrary
    sml.remove_collisions(mesh)
    body = mesh.get_editor_property("body_setup")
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
    b = unreal.load_asset(target).get_bounding_box()
    log("%s min=(%.0f, %.0f, %.0f) max=(%.0f, %.0f, %.0f)" % (name, b.min.x, b.min.y, b.min.z, b.max.x, b.max.y, b.max.z))
    return target


def height(mesh_path):
    b = unreal.load_asset(mesh_path).get_bounding_box()
    return b.max.z - b.min.z


# name -> (source dir, fbx, tex dir, mesh name, target height in cm or None, collision)
PROPS = {
    "rocket1": ("Rockets/rocket1_delivery", "rocket1_delivery.fbx", "rocket1_delivery_tex", "SM_Rocket1_Delivery", 2000.0, "hull"),
    "rocket2": ("Rockets/R2_hab", "rocket2_hab.fbx", ".", "SM_Rocket2_Hab", 1800.0, "hull"),
    "rocket3": ("Rockets/rocket3_supply", "rocket3_supply.fbx", "rocket3_supply_tex", "SM_Rocket3_Supply", 1800.0, "hull"),
    "rocket4": ("Rockets/rocket4_poi", "rocket4_poi.fbx", "rocket4_poi_tex", "SM_Rocket4_Poi", 2200.0, "hull"),
    "nose": ("Rockets/nose_ejected", "nose_ejected.fbx", "nose_ejected_tex", "SM_NoseEjected", None, "complex"),
    "wreck": ("Rockets/wreck_bottom", "wreck_bottom.fbx", "wreck_bottom_tex", "SM_WreckBottom", None, "hull"),
    "lamp": ("Rockets/work_lamp", "work_lamp.fbx", "work_lamp_tex", "SM_WorkLamp", None, "hull"),
}


def prop(key, scale=None):
    src, fbx, texdir, name, target, coll = PROPS[key]
    folder = "/Game/Site/Props335/" + name[3:]
    stage = folder + "/Stage"
    if eal.does_directory_exist(stage):
        eal.delete_directory(stage)
    s = scale or 1.0
    import_fbx(os.path.join(IMPORT, src, fbx), stage, s)
    mesh = meshes_in(stage)[0]
    if scale is None and target:
        h = height(mesh)
        s = target / h
        log("%s native height %.1f cm, rescale x%.3f to %.0f cm" % (name, h, s, target))
        eal.delete_directory(stage)
        import_fbx(os.path.join(IMPORT, src, fbx), stage, s)
        mesh = meshes_in(stage)[0]
    t = os.path.join(IMPORT, src, texdir)
    base = texture(os.path.join(t, "texture_diffuse.png"), folder, "color", name + "_BC")
    nrm = texture(os.path.join(t, "texture_normal.png"), folder, "normal", name + "_N")
    orm = texture(os.path.join(t, "texture_pbr.png"), folder, "mask", name + "_ORM")
    mi = material("MI_" + name[3:], folder, base, nrm, orm)
    install(mesh, name, mi, coll)
    if eal.does_directory_exist(stage):
        eal.delete_directory(stage)
    eal.save_directory(folder, only_if_is_dirty=True, recursive=True)


def props(keys=None):
    for k in (keys or PROPS):
        prop(k)


# ----------------------------------------------------------------------------------------- fractured rocks
FRACT = os.path.join(IMPORT, "Rocks", "v2", "fractured", "fractured")


def rocks_fractured():
    for src in ("A", "B", "C", "Block", "Boulder", "Layered", "Slab"):
        d = os.path.join(FRACT, "SM_Rock_" + src)
        folder = "/Game/Site/Rocks/Fractured/" + src
        t = os.path.join(d, "textures")
        base = texture(os.path.join(t, "SM_Rock_%s_BC.jpg" % src), folder, "color")
        nrm = texture(os.path.join(t, "SM_Rock_%s_N.jpg" % src), folder, "normal")
        orm = texture(os.path.join(t, "SM_Rock_%s_ORM.jpg" % src), folder, "mask")
        mi = material("MI_Frac_" + src, folder, base, nrm, orm)
        for fn in sorted(os.listdir(d)):
            if not fn.endswith(".fbx"):
                continue
            name = fn[:-4]
            stage = folder + "/Stage_" + name
            import_fbx(os.path.join(d, fn), stage)
            install(meshes_in(stage)[0], name, mi, "hull")
            eal.delete_directory(stage)
        eal.save_directory(folder, only_if_is_dirty=True, recursive=True)


def rocks_update():
    """Rock B v3 in place of the old SM_Rock_B; texture caps on the existing rocks."""
    v3 = os.path.join(IMPORT, "Rocks", "v2", "B_v3")
    folder = "/Game/Site/Rocks/Rock_B"
    t = os.path.join(v3, "textures")
    base = texture(os.path.join(t, "SM_Rock_B_BC.jpg"), folder, "color")
    nrm = texture(os.path.join(t, "SM_Rock_B_N.jpg"), folder, "normal")
    orm = texture(os.path.join(t, "SM_Rock_B_ORM.jpg"), folder, "mask")
    mi = material("MI_Rock_B", folder, base, nrm, orm)
    stage = folder + "/Stage"
    import_fbx(os.path.join(v3, "SM_Rock_B.fbx"), stage)
    install(meshes_in(stage)[0], "SM_Rock_B", mi, "hull")
    eal.delete_directory(stage)
    eal.save_directory(folder, only_if_is_dirty=True, recursive=True)
    for a in reg.get_assets_by_path("/Game/Site/Rocks", recursive=True):
        if str(a.asset_class_path.asset_name) != "Texture2D" or "/Fractured/" in str(a.package_name):
            continue
        tex = unreal.load_asset(str(a.package_name))
        small = any(k in str(a.package_name) for k in ("Pebble", "Ventifact"))
        cap = 1024 if small else MAXTEX
        if tex.get_editor_property("max_texture_size") != cap:
            tex.set_editor_property("max_texture_size", cap)
            eal.save_loaded_asset(tex)
            log("cap %d  %s" % (cap, a.package_name))


def run(what):
    {"props": props, "rocks_fractured": rocks_fractured, "rocks_update": rocks_update}[what]()
