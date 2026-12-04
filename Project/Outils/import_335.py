# Headless import of Catalogue_GameJam/Props/3.35 into MegaJam2026.
# Run with the editor closed:
#   powershell -File Project\Outils\headless_import.ps1 -Script Project\Outils\import_335.py
# Does not touch Source, Site.json, Lang, or tracking files.
import os
import sys
import traceback
import json
import unreal

PROJECT = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
CATALOGUE = os.path.normpath(os.path.join(PROJECT, "..", "Catalogue_GameJam"))
SRC = os.path.join(CATALOGUE, "Props", "3.35")
MESHES = "/Game/Site/Meshes/"
MESHES335 = "/Game/Site/Meshes/335/"
PROPS335 = "/Game/Site/Props335/"
ROBOT = "/Game/Robot/Humanoid"
GLTF_PARENT = "/InterchangeAssets/gltf/MaterialInstances/MI_Default_Opaque_DS.MI_Default_Opaque_DS"
MANNY = "/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple"
REPORT_PATH = os.path.join(os.environ.get("TEMP", PROJECT), "mj_import_335_report.json")

tools = unreal.AssetToolsHelpers.get_asset_tools()
eal = unreal.EditorAssetLibrary
reg = unreal.AssetRegistryHelpers.get_asset_registry()
mel = unreal.MaterialEditingLibrary

report = {
    "replaced": [],
    "created": [],
    "failed": [],
    "sizes_cm": {},
    "notes": [],
    "robot": {},
    "yaw_fix_deg": {},
    "untouched": [],
}


def log(msg):
    line = "[MJ import] " + str(msg)
    unreal.log(line)
    print(line)


def note(msg):
    log(msg)
    report["notes"].append(str(msg))


def fail(name, msg):
    log("FAIL %s: %s" % (name, msg))
    report["failed"].append({"name": name, "error": str(msg)})


def try_set(obj, name, value):
    try:
        obj.set_editor_property(name, value)
        return True
    except Exception:
        return False


def assets_in(folder, cls=None):
    if not eal.does_directory_exist(folder):
        return []
    out = []
    for a in reg.get_assets_by_path(folder, recursive=True):
        kind = str(a.asset_class_path.asset_name)
        if cls is None or kind == cls:
            out.append((kind, str(a.package_name)))
    return out


def drop_dir(folder):
    if eal.does_directory_exist(folder):
        eal.delete_directory(folder)


def import_task(path, dest, dest_name=None):
    t = unreal.AssetImportTask()
    t.filename = path
    t.destination_path = dest
    if dest_name:
        t.destination_name = dest_name
    t.automated = True
    t.replace_existing = True
    t.save = False
    tools.import_asset_tasks([t])
    return list(t.imported_object_paths) if t.imported_object_paths else []


def import_interchange(path, dest, scale=1.0, skeletal=False, animations=False, materials=False, textures=False):
    manager = unreal.InterchangeManager.get_interchange_manager_scripted()
    source = unreal.InterchangeManager.create_source_data(path)
    pipeline = unreal.new_object(unreal.InterchangeGenericAssetsPipeline)
    try_set(pipeline, "import_offset_uniform_scale", float(scale))
    try:
        mat_pipe = pipeline.get_editor_property("material_pipeline")
        try_set(mat_pipe, "import_materials", materials)
        tex_pipe = None
        try:
            tex_pipe = mat_pipe.get_editor_property("texture_pipeline")
        except Exception:
            pass
        if tex_pipe is None:
            try:
                tex_pipe = pipeline.get_editor_property("texture_pipeline")
            except Exception:
                pass
        if tex_pipe is not None:
            try_set(tex_pipe, "import_textures", textures)
    except Exception as e:
        log("material pipeline skip: %s" % e)
    try:
        mesh_pipe = pipeline.get_editor_property("mesh_pipeline")
        try_set(mesh_pipe, "import_static_meshes", not skeletal)
        try_set(mesh_pipe, "import_skeletal_meshes", skeletal)
        try_set(mesh_pipe, "import_morph_targets", False)
    except Exception as e:
        log("mesh pipeline skip: %s" % e)
    try:
        anim_pipe = pipeline.get_editor_property("animation_pipeline")
        try_set(anim_pipe, "import_animations", animations)
        try_set(anim_pipe, "import_bone_tracks", True)
    except Exception as e:
        log("anim pipeline skip: %s" % e)
    params = unreal.ImportAssetParameters()
    try_set(params, "is_automated", True)
    try:
        params.get_editor_property("override_pipelines").append(pipeline)
    except Exception:
        try_set(params, "override_pipelines", [pipeline])
    ok = manager.import_asset(dest, source, params)
    return bool(ok)


def first_mesh(folder, cls="StaticMesh"):
    found = [p for kind, p in assets_in(folder, cls)]
    if not found:
        return None
    return found[0]


def box_size(mesh):
    b = mesh.get_bounding_box()
    return (
        float(b.max.x - b.min.x),
        float(b.max.y - b.min.y),
        float(b.max.z - b.min.z),
        float(b.min.x), float(b.min.y), float(b.min.z),
        float(b.max.x), float(b.max.y), float(b.max.z),
    )


def triangle_count(mesh):
    for call in (
        lambda: mesh.get_num_triangles(0),
        lambda: mesh.get_num_triangles(),
        lambda: unreal.EditorStaticMeshLibrary.get_number_of_triangles(mesh, 0),
    ):
        try:
            n = call()
            if n is not None:
                return int(n)
        except Exception:
            continue
    return -1


def size_error(got, target):
    # got/target are (x,y,z) in cm. Return max relative error and scale hint.
    errs = []
    for a, b in zip(got[:3], target):
        if b <= 0.01:
            continue
        errs.append(abs(a - b) / b)
    return max(errs) if errs else 0.0


def texture(path, folder, kind, name=None, maxsize=2048):
    name = name or os.path.splitext(os.path.basename(path))[0]
    import_task(path, folder, name)
    tex = unreal.load_asset(folder + "/" + name)
    if not tex:
        raise RuntimeError("texture not imported: %s" % path)
    if kind == "normal":
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
        tex.set_editor_property("srgb", False)
    elif kind == "mask":
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_MASKS)
        tex.set_editor_property("srgb", False)
    try_set(tex, "power_of_two_mode", unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)
    try_set(tex, "max_texture_size", maxsize)
    eal.save_asset(folder + "/" + name)
    return tex


def make_mi(name, folder, base, normal=None, orm=None, metal=None, rough=None):
    path = folder + "/" + name
    if eal.does_asset_exist(path):
        mi = unreal.load_asset(path)
    else:
        mi = tools.create_asset(name, folder, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    parent = unreal.load_asset(GLTF_PARENT)
    if not parent:
        raise RuntimeError("missing glTF parent " + GLTF_PARENT)
    mel.set_material_instance_parent(mi, parent)
    mel.set_material_instance_texture_parameter_value(mi, "BaseColorTexture", base)
    if normal:
        mel.set_material_instance_texture_parameter_value(mi, "NormalTexture", normal)
    if orm:
        mel.set_material_instance_texture_parameter_value(mi, "MetallicRoughnessTexture", orm)
    if metal is not None:
        mel.set_material_instance_scalar_parameter_value(mi, "MetallicFactor", float(metal))
    if rough is not None:
        mel.set_material_instance_scalar_parameter_value(mi, "RoughnessFactor", float(rough))
    mel.update_material_instance(mi)
    eal.save_asset(path)
    return mi


def apply_collision(mesh, mode):
    sml = unreal.EditorStaticMeshLibrary
    try:
        sml.remove_collisions(mesh)
    except Exception as e:
        log("remove_collisions: %s" % e)
    body = mesh.get_editor_property("body_setup")
    if mode == "complex":
        body.set_editor_property("collision_trace_flag", unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
        return
    body.set_editor_property("collision_trace_flag", unreal.CollisionTraceFlag.CTF_USE_DEFAULT)
    try:
        if mode == "box":
            sml.add_simple_collisions(mesh, unreal.ScriptingCollisionShapeType.BOX)
        elif mode == "hull":
            sml.set_convex_decomposition_collisions(mesh, 4, 12, 100000)
    except Exception as e:
        log("collision %s failed (%s), falling back to complex" % (mode, e))
        body.set_editor_property("collision_trace_flag", unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)


def enable_nanite(mesh):
    try:
        nanite = mesh.get_editor_property("nanite_settings")
        nanite.enabled = True
        mesh.set_editor_property("nanite_settings", nanite)
    except Exception as e:
        log("nanite skip: %s" % e)


def install_static(source, target, mi, collision):
    mesh = unreal.load_asset(source)
    if mi is not None:
        for i in range(len(mesh.static_materials)):
            mesh.set_material(i, mi)
    enable_nanite(mesh)
    apply_collision(mesh, collision)
    if source != target:
        if eal.does_asset_exist(target):
            eal.delete_asset(target)
        eal.rename_asset(source, target)
    eal.save_asset(target)
    mesh = unreal.load_asset(target)
    size = box_size(mesh)
    tris = triangle_count(mesh)
    log("%s  size=(%.1f, %.1f, %.1f) cm  minz=%.2f  tris=%s  collision=%s" % (
        target, size[0], size[1], size[2], size[5], tris, collision))
    return mesh, size, tris


def import_glb_scaled(glb_path, stage, target_cm):
    """Import a GLB, measure, reimport with a uniform scale if it misses the target by >4%."""
    drop_dir(stage)
    eal.make_directory(stage)
    scale = 1.0
    used = "task"
    try:
        if import_interchange(glb_path, stage, scale=1.0, skeletal=False, animations=False, materials=False, textures=False):
            used = "interchange"
        else:
            import_task(glb_path, stage)
            used = "task"
    except Exception as e:
        log("interchange error (%s), AssetImportTask" % e)
        import_task(glb_path, stage)
        used = "task"
    source = first_mesh(stage, "StaticMesh")
    if not source:
        raise RuntimeError("no static mesh after import of %s (%s)" % (glb_path, used))
    mesh = unreal.load_asset(source)
    size = box_size(mesh)
    err = size_error(size, target_cm) if target_cm else 0.0
    if target_cm and err > 0.04:
        # If the mesh is ~100x too small/large, or uniformly off, reimport with a scale.
        ratios = [(size[i] / target_cm[i]) if target_cm[i] > 0.01 else 1.0 for i in range(3)]
        # Only rescale when the error is a uniform unit/scale issue (all three axes off by a similar ratio).
        # An axis swap (Y/Z) must not be "fixed" by stretching one axis.
        positive = [r for r in ratios if r > 1e-6]
        uniform = (max(positive) / min(positive) < 1.3) if positive else False
        if not uniform:
            log("size mismatch is not uniform for %s: got (%.1f, %.1f, %.1f) want (%.1f, %.1f, %.1f) ratios=%s — leaving as imported" % (
                os.path.basename(glb_path), size[0], size[1], size[2],
                target_cm[0], target_cm[1], target_cm[2], ["%.3f" % r for r in ratios]))
            return source, size, err, used, scale
        axis = max(range(3), key=lambda i: target_cm[i])
        if size[axis] > 0.001:
            scale = target_cm[axis] / size[axis]
        else:
            scale = 1.0
        log("rescale %s: got (%.1f, %.1f, %.1f) want (%.1f, %.1f, %.1f) ratios=%s scale=%.4f" % (
            os.path.basename(glb_path), size[0], size[1], size[2],
            target_cm[0], target_cm[1], target_cm[2],
            ["%.3f" % r for r in ratios], scale))
        drop_dir(stage)
        eal.make_directory(stage)
        ok = False
        try:
            ok = import_interchange(glb_path, stage, scale=scale, skeletal=False, animations=False, materials=False, textures=False)
        except Exception as e:
            log("scaled interchange failed: %s" % e)
        if not ok:
            # Last resort: import then hope default was already close; keep first result if scale is ~1
            import_task(glb_path, stage)
        source = first_mesh(stage, "StaticMesh")
        if not source:
            raise RuntimeError("no static mesh after rescale of " + glb_path)
        mesh = unreal.load_asset(source)
        size = box_size(mesh)
        err = size_error(size, target_cm)
        used = "interchange-scaled" if ok else "task-unscaled"
    return source, size, err, used, scale


# --------------------------------------------------------------------------------- line 1 drop-in props
# target_cm is UE (X, Y, Z) = Blender (X, Y, Z) * 100. README lists X x Y x Z in metres.
LINE1 = [
    # name, target_cm, collision, replaces_existing
    ("SM_DebrisRamp",   (189.0, 400.0, 116.0), "complex", True),
    ("SM_Debris_A",     (199.0, 300.0, 194.0), "hull", True),
    ("SM_Debris_B",     (258.0, 400.0, 232.0), "hull", True),
    ("SM_Debris_C",     (132.0, 200.0, 130.0), "hull", False),
    ("SM_HullPanel",    (145.0, 220.0,  30.0), "hull", True),
    ("SM_DrillControl", (111.0, 133.0, 130.0), "hull", True),
    ("SM_PowerCell",    ( 45.0,  27.0,  31.0), "hull", True),
    ("SM_SupplyCrate",  ( 88.0, 100.0,  91.0), "hull", True),
    ("SM_ToolKit",      ( 60.0,  47.0,  38.0), "hull", True),
    ("SM_O2Tank",       ( 12.0,  12.0,  55.0), "box", False),
    ("SM_O2Rack",       ( 69.0,  81.0,  75.0), "hull", False),
]


def line1_tex_path(name):
    short = name[3:]  # DebrisRamp, Debris_A, ...
    folder = os.path.join(SRC, name)
    candidate = os.path.join(folder, "T_%s_BaseColor.png" % short)
    if os.path.isfile(candidate):
        return candidate
    for fn in os.listdir(folder):
        if fn.lower().endswith(".png") and "basecolor" in fn.lower():
            return os.path.join(folder, fn)
    raise RuntimeError("no base colour for " + name)


def import_line1():
    log("==== line 1 props ====")
    for name, target, collision, existed in LINE1:
        try:
            glb = os.path.join(SRC, name, name + ".glb")
            if not os.path.isfile(glb):
                fail(name, "missing " + glb)
                continue
            folder = PROPS335 + name[3:]
            stage = folder + "/Stage"
            source, size, err, used, scale = import_glb_scaled(glb, stage, target)
            tex = texture(line1_tex_path(name), folder, "color", "T_%s_BaseColor" % name[3:])
            mi = make_mi("MI_%s" % name[3:], folder, tex, metal=0.3, rough=0.6)
            target_path = MESHES + name
            replaced = eal.does_asset_exist(target_path)
            mesh, size, tris = install_static(source, target_path, mi, collision)
            drop_dir(stage)
            eal.save_directory(folder, only_if_is_dirty=True, recursive=True)
            rec = {
                "path": target_path,
                "size_cm": [round(size[0], 1), round(size[1], 1), round(size[2], 1)],
                "target_cm": list(target),
                "min_z": round(size[5], 2),
                "tris": tris,
                "error": round(err, 4) if err is not None else None,
                "import": used,
                "scale": scale,
                "collision": collision,
                "material": folder + "/MI_%s" % name[3:],
                "replaced": replaced,
            }
            report["sizes_cm"][name] = rec
            (report["replaced"] if replaced else report["created"]).append(target_path)
            if err > 0.08:
                note("%s size still off by %.0f%% vs target %s" % (name, err * 100, target))
        except Exception:
            fail(name, traceback.format_exc())


# --------------------------------------------------------------------------------- line 2 new meshes
# dims_m is Blender (X, Y long side, Z height). yaw_fix_deg is for a later Site.json pass.
LINE2 = [
    ("DropPod",      "SM_DropPod_Closed", (2.40,  1.67,  1.27), "hull",     0),
    ("DropPod",      "SM_DropPod_Open",   (2.40,  1.60,  2.26), "complex",  0),
    ("TunnelPortal", "SM_TunnelPortal",   (14.39, 24.00, 12.64), "complex", 0),
    ("BatteryBank",  "SM_BatteryBank",    (3.52,  8.00,  4.55), "hull",   -39),
    ("Quarters",     "SM_Quarters_v2",    (29.15, 30.00, 10.26), "complex", -5),
    ("Refinery",     "SM_Refinery_v2",    (20.89, 30.00, 26.75), "complex", 44),
    ("Hub",          "SM_Hub_v2",         (35.90, 36.00, 24.46), "complex", -3),
    ("Greenhouse",   "SM_Greenhouse_v2",  (40.00, 20.78, 11.27), "complex", 33),
]


def line2_tex_kinds(name):
    # Classified from mean RGB: _0 is always base colour.
    # Drop pods + portal pack ORM in _1 and normal in _2; the city buildings do the opposite.
    if name in ("SM_DropPod_Closed", "SM_DropPod_Open", "SM_TunnelPortal"):
        return {0: "color", 1: "mask", 2: "normal"}
    return {0: "color", 1: "normal", 2: "mask"}


def import_line2():
    log("==== line 2 props ====")
    for folder_name, name, dims_m, collision, yaw in LINE2:
        try:
            report["yaw_fix_deg"][name] = yaw
            glb = os.path.join(SRC, folder_name, name + ".glb")
            if not os.path.isfile(glb):
                fail(name, "missing " + glb)
                continue
            target = tuple(d * 100.0 for d in dims_m)
            folder = PROPS335 + name[3:]
            stage = folder + "/Stage"
            source, size, err, used, scale = import_glb_scaled(glb, stage, target)
            kinds = line2_tex_kinds(name)
            texs = {}
            tdir = os.path.join(SRC, folder_name, "textures")
            for idx, kind in kinds.items():
                fn = "T_%s_%d.png" % (name, idx)
                path = os.path.join(tdir, fn)
                if not os.path.isfile(path):
                    raise RuntimeError("missing texture " + path)
                suffix = {"color": "BC", "normal": "N", "mask": "ORM"}[kind]
                texs[kind] = texture(path, folder, kind, name + "_" + suffix)
            mi = make_mi("MI_" + name[3:], folder, texs["color"], texs.get("normal"), texs.get("mask"))
            target_path = MESHES335 + name
            if eal.does_asset_exist(MESHES + name):
                note("%s exists at %s — writing the new mesh to %s instead (no overwrite)" % (
                    name, MESHES + name, target_path))
            mesh, size, tris = install_static(source, target_path, mi, collision)
            drop_dir(stage)
            eal.save_directory(folder, only_if_is_dirty=True, recursive=True)
            rec = {
                "path": target_path,
                "size_cm": [round(size[0], 1), round(size[1], 1), round(size[2], 1)],
                "target_cm": [round(v, 1) for v in target],
                "min_z": round(size[5], 2),
                "tris": tris,
                "error": round(err, 4),
                "import": used,
                "scale": scale,
                "collision": collision,
                "material": folder + "/MI_%s" % name[3:],
                "yaw_fix_deg": yaw,
                "replaced": False,
            }
            report["sizes_cm"][name] = rec
            report["created"].append(target_path)
            if err > 0.08:
                note("%s size still off by %.0f%% vs target %s" % (name, err * 100, rec["target_cm"]))
        except Exception:
            fail(name, traceback.format_exc())



# --------------------------------------------------------------------------------- line 2b (Meshy image-to-3D)
# dims_m is Blender (X, Y, Z height) after post.py. Textures are always _0 colour, _1 ORM, _2 normal.
LINE2B = [
    ("RobotDepot",         "SM_RobotDepot",         (8.00, 6.73, 4.63), "complex",  0),
    ("RobotChargeStation", "SM_RobotChargeStation", (0.82, 1.20, 2.73), "hull",     0),
    ("SolarArray",         "SM_SolarArray",         (10.00, 2.28, 2.55), "hull",     0),
    ("Airlock",            "SM_Airlock",            (4.00, 2.14, 2.21), "complex",  0),
    ("BrokenSolar",        "SM_BrokenSolar",        (3.00, 1.89, 0.37), "hull",    -6),
]


def import_line2b():
    log("==== line 2b Meshy props ====")
    kinds = {0: "color", 1: "mask", 2: "normal"}
    for folder_name, name, dims_m, collision, yaw in LINE2B:
        try:
            report["yaw_fix_deg"][name] = yaw
            glb = os.path.join(SRC, folder_name, name + ".glb")
            if not os.path.isfile(glb):
                fail(name, "missing " + glb)
                continue
            target = tuple(d * 100.0 for d in dims_m)
            folder = PROPS335 + name[3:]
            stage = folder + "/Stage"
            source, size, err, used, scale = import_glb_scaled(glb, stage, target)
            texs = {}
            tdir = os.path.join(SRC, folder_name, "textures")
            for idx, kind in kinds.items():
                fn = "T_%s_%d.png" % (name, idx)
                path = os.path.join(tdir, fn)
                if not os.path.isfile(path):
                    raise RuntimeError("missing texture " + path)
                suffix = {"color": "BC", "normal": "N", "mask": "ORM"}[kind]
                texs[kind] = texture(path, folder, kind, name + "_" + suffix)
            mi = make_mi("MI_" + name[3:], folder, texs["color"], texs.get("normal"), texs.get("mask"))
            target_path = MESHES335 + name
            if eal.does_asset_exist(MESHES + name):
                note("%s exists at %s — writing the new mesh to %s instead (no overwrite)" % (
                    name, MESHES + name, target_path))
            mesh, size, tris = install_static(source, target_path, mi, collision)
            drop_dir(stage)
            eal.save_directory(folder, only_if_is_dirty=True, recursive=True)
            rec = {
                "path": target_path,
                "size_cm": [round(size[0], 1), round(size[1], 1), round(size[2], 1)],
                "target_cm": [round(v, 1) for v in target],
                "min_z": round(size[5], 2),
                "tris": tris,
                "error": round(err, 4),
                "import": used,
                "scale": scale,
                "collision": collision,
                "material": folder + "/MI_%s" % name[3:],
                "yaw_fix_deg": yaw,
                "replaced": False,
            }
            report["sizes_cm"][name] = rec
            report["created"].append(target_path)
            if err > 0.08:
                note("%s size still off by %.0f%% vs target %s" % (name, err * 100, rec["target_cm"]))
        except Exception:
            fail(name, traceback.format_exc())


GROUND2K_SETS = ("MarsDust", "MarsGravel", "MarsRockSlab")
GROUND2K_DEST = "/Game/Site/Ground2K"


def import_ground2k():
    log("==== Ground2K tileable sets ====")
    src = os.path.join(SRC, "Ground2K")
    if not os.path.isdir(src):
        fail("Ground2K", "missing " + src)
        return
    eal.make_directory(GROUND2K_DEST)
    for short in GROUND2K_SETS:
        try:
            files = {
                "color":  ("T_Ground_%s_BaseColor.png" % short, "T_Ground_%s_BC" % short),
                "normal": ("T_Ground_%s_NormalDX.png" % short, "T_Ground_%s_N" % short),
                "mask":   ("T_Ground_%s_ORM.png" % short, "T_Ground_%s_ORM" % short),
            }
            texs = {}
            for kind, (fn, dest_name) in files.items():
                path = os.path.join(src, fn)
                if not os.path.isfile(path):
                    raise RuntimeError("missing " + path)
                texs[kind] = texture(path, GROUND2K_DEST, kind, dest_name)
            mi = make_mi("MI_Ground_%s" % short, GROUND2K_DEST, texs["color"], texs["normal"], texs["mask"])
            path = GROUND2K_DEST + "/MI_Ground_%s" % short
            rec = {
                "path": path,
                "textures": {
                    "BaseColorTexture": GROUND2K_DEST + "/" + files["color"][1],
                    "NormalTexture": GROUND2K_DEST + "/" + files["normal"][1],
                    "MetallicRoughnessTexture": GROUND2K_DEST + "/" + files["mask"][1],
                },
                "source_normal": "NormalDX",
                "source_orm": "ORM (R=AO, G=Roughness, B=Metallic)",
            }
            report.setdefault("ground2k", {})[short] = rec
            report["created"].append(path)
            log("Ground2K %s -> %s" % (short, path))
            eal.save_directory(GROUND2K_DEST, only_if_is_dirty=True, recursive=True)
        except Exception:
            fail("Ground2K_" + short, traceback.format_exc())


# --------------------------------------------------------------------------------- robot
ANIM_MAP = {
    "human_000090": ("AS_Idle", True, "idle, looping"),
    "human_000089": ("AS_Walk", True, "walking, looping"),
    "human_000029": ("AS_Jog", True, "jogging, looping"),
    "human_000049": ("AS_CarryRun", True, "carry run, looping"),
    "human_000025": ("AS_HappyIdle", True, "happy idle, looping"),
    "human_000050": ("AS_SadIdle", True, "sad idle / low battery, looping"),
    "human_000074": ("AS_Dying", False, "OFFLINE collapse; travels (root motion)"),
    "human_000000": ("AS_Reboot", False, "arm stretching / reboot, not looping"),
}


def import_fbx_skeletal(path, dest, scale=1.0):
    t = unreal.AssetImportTask()
    t.filename = path
    t.destination_path = dest
    t.automated = True
    t.replace_existing = True
    t.save = False
    ui = unreal.FbxImportUI()
    try_set(ui, "import_mesh", True)
    try_set(ui, "import_as_skeletal", True)
    try_set(ui, "import_animations", True)
    try_set(ui, "import_materials", False)
    try_set(ui, "import_textures", False)
    try_set(ui, "automated_import_should_detect_type", False)
    try_set(ui, "mesh_type_to_import", unreal.FBXImportType.FBXIT_SKELETAL_MESH)
    try_set(ui, "create_physics_asset", False)
    try:
        d = ui.skeletal_mesh_import_data
        try_set(d, "import_uniform_scale", float(scale))
        try_set(d, "convert_scene", True)
        try_set(d, "convert_scene_unit", True)
        try_set(d, "normal_import_method", unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS)
    except Exception as e:
        log("skeletal import data: %s" % e)
    try:
        a = ui.anim_sequence_import_data
        try_set(a, "import_bone_tracks", True)
        try_set(a, "animation_length", unreal.FBXAnimationLengthType.FBXALET_EXPORTED_TIME)
        try_set(a, "convert_scene", True)
        try_set(a, "convert_scene_unit", True)
        try_set(a, "import_uniform_scale", float(scale))
    except Exception as e:
        log("anim import data: %s" % e)
    t.options = ui
    tools.import_asset_tasks([t])
    return list(t.imported_object_paths) if t.imported_object_paths else []


def skeletal_height_cm(mesh):
    try:
        b = mesh.get_bounds()
        origin, extent = b.origin, b.box_extent
        return float(origin.z + extent.z), (float(extent.x * 2), float(extent.y * 2), float(extent.z * 2)), (
            float(origin.x - extent.x), float(origin.y - extent.y), float(origin.z - extent.z)
        )
    except Exception as e:
        log("skeletal bounds: %s" % e)
        return -1, (0, 0, 0), (0, 0, 0)


def make_screen_master(dest):
    """Engine glTF instances are already compiled. A new Material cannot be compiled under -nullrhi."""
    for path in (
        "/InterchangeAssets/gltf/MaterialInstances/MI_Unlit_Opaque_DS.MI_Unlit_Opaque_DS",
        GLTF_PARENT,
    ):
        parent = unreal.load_asset(path)
        if parent:
            log("screen parent " + path)
            return parent
    raise RuntimeError("no glTF parent material for robot faces")


def make_face_mi(master, dest, name, tex):
    path = dest + "/" + name
    if eal.does_asset_exist(path):
        mi = unreal.load_asset(path)
    else:
        mi = tools.create_asset(name, dest, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    mel.set_material_instance_parent(mi, master)
    # Face is a 512 emissive screen; also plug BaseColor so it reads if emissive is dark.
    for pname in ("EmissiveTexture", "BaseColorTexture"):
        try:
            mel.set_material_instance_texture_parameter_value(mi, pname, tex)
        except Exception as e:
            log("face param %s: %s" % (pname, e))
    try:
        mel.set_material_instance_vector_parameter_value(mi, "EmissiveFactor", unreal.LinearColor(3.0, 3.0, 3.0, 1.0))
    except Exception as e:
        log("EmissiveFactor: %s" % e)
    try:
        mel.set_material_instance_scalar_parameter_value(mi, "EmissiveStrength", 3.0)
    except Exception as e:
        log("EmissiveStrength: %s" % e)
    try:
        if hasattr(mel, "set_material_instance_static_switch_parameter_value"):
            mel.set_material_instance_static_switch_parameter_value(mi, "bHasEmissiveTexture", True)
            mel.set_material_instance_static_switch_parameter_value(mi, "bHasBaseColorTexture", True)
    except Exception as e:
        log("static switch: %s" % e)
    mel.update_material_instance(mi)
    eal.save_asset(path)
    return mi


def make_ik_rig(name, dest, skeletal_mesh):
    path = dest + "/" + name
    if eal.does_asset_exist(path):
        eal.delete_asset(path)
    rig = tools.create_asset(name, dest, unreal.IKRigDefinition, unreal.IKRigDefinitionFactory())
    ctrl = unreal.IKRigController.get_controller(rig)
    ctrl.set_skeletal_mesh(skeletal_mesh)
    ok = ctrl.apply_auto_generated_retarget_definition()
    chains = []
    try:
        chains = list(ctrl.get_retarget_chains())
    except Exception:
        pass
    log("%s auto retarget definition: %s, chains=%s" % (name, ok, [str(c) for c in chains]))
    eal.save_asset(path)
    return rig, ok, [str(c) for c in chains]


def make_retargeter(dest, ik_src, ik_tgt, mesh_src, mesh_tgt):
    name = "RTG_MannyToRobotHumanoid"
    path = dest + "/" + name
    if eal.does_asset_exist(path):
        eal.delete_asset(path)
    rtg = tools.create_asset(name, dest, unreal.IKRetargeter, unreal.IKRetargetFactory())
    rc = unreal.IKRetargeterController.get_controller(rtg)
    S, T = unreal.RetargetSourceOrTarget.SOURCE, unreal.RetargetSourceOrTarget.TARGET
    rc.set_ik_rig(S, ik_src)
    rc.set_ik_rig(T, ik_tgt)
    try:
        rc.set_preview_mesh(S, mesh_src)
        rc.set_preview_mesh(T, mesh_tgt)
    except Exception as e:
        log("preview mesh: %s" % e)
    try:
        rc.add_default_ops()
        rc.assign_ik_rig_to_all_ops(S, ik_src)
        rc.assign_ik_rig_to_all_ops(T, ik_tgt)
    except Exception as e:
        log("default ops: %s" % e)
    mapped = None
    # Mixamo vs mannequin names will not match EXACT; prefer a fuzzy/closest map.
    for typ_name in ("FUZZY", "CLOSEST", "EXACT"):
        typ = getattr(unreal.AutoMapChainType, typ_name, None)
        if typ is None:
            continue
        try:
            rc.auto_map_chains(typ, True)
            mapped = typ_name
            log("auto_map_chains used %s" % typ_name)
            break
        except Exception as e:
            log("auto_map_chains %s failed: %s" % (typ_name, e))
    eal.save_asset(path)
    return path, mapped


def import_robot():
    log("==== robot humanoid ====")
    info = report["robot"]
    root = os.path.join(SRC, "RobotHumanoid")
    fbx = os.path.join(root, "SK_RobotHumanoid_Rigged_8anims.fbx")
    glb = os.path.join(root, "SM_RobotHumanoid.glb")
    if eal.does_asset_exist(MESHES + "SM_Robot"):
        info["sm_robot_untouched"] = MESHES + "SM_Robot"
        report["untouched"].append(MESHES + "SM_Robot")
    stage = ROBOT + "/Stage"
    try:
        # textures + materials first
        tdir = os.path.join(root, "Textures")
        base = texture(os.path.join(tdir, "T_RobotHumanoid_BaseColor.png"), ROBOT, "color")
        nrm = texture(os.path.join(tdir, "T_RobotHumanoid_Normal.png"), ROBOT, "normal")
        orm = texture(os.path.join(tdir, "T_RobotHumanoid_MetalRough.png"), ROBOT, "mask")
        body_mi = make_mi("MI_RobotHumanoid", ROBOT, base, nrm, orm)
        faces_dest = ROBOT + "/Faces"
        eal.make_directory(faces_dest)
        screen_master = make_screen_master(ROBOT)
        face_mis = {}
        faces_src = os.path.join(root, "Faces")
        for fn in sorted(os.listdir(faces_src)):
            if not (fn.startswith("T_RobotFace_") and fn.lower().endswith(".png")):
                continue
            tex = texture(os.path.join(faces_src, fn), faces_dest, "color", fn[:-4])
            mi_name = "MI_" + fn[2:-4]  # MI_RobotFace_Archi
            face_mis[fn[:-4]] = make_face_mi(screen_master, faces_dest, mi_name, tex).get_path_name()
        default_face = face_mis.get("T_RobotFace_Sentinel") or list(face_mis.values())[0]
        default_face_asset = unreal.load_asset(default_face.split(".")[0] if "." in default_face else default_face)
        info["faces"] = face_mis
        info["default_face"] = default_face

        # skeletal FBX
        drop_dir(stage)
        eal.make_directory(stage)
        imported = []
        used = "fbx-ui"
        try:
            imported = import_fbx_skeletal(fbx, stage, scale=1.0)
            log("fbx imported_object_paths=%s" % imported)
        except Exception as e:
            log("FbxImportUI failed (%s), trying Interchange" % e)
            used = "interchange"
            import_interchange(fbx, stage, scale=1.0, skeletal=True, animations=True, materials=False, textures=False)
        staged = assets_in(stage)
        for kind, path in staged:
            log("staged %s %s" % (kind, path))
        sk_src = first_mesh(stage, "SkeletalMesh")
        if not sk_src:
            # maybe Interchange needed
            if used == "fbx-ui":
                log("no skeletal mesh from FbxImportUI, trying Interchange")
                drop_dir(stage)
                eal.make_directory(stage)
                import_interchange(fbx, stage, scale=1.0, skeletal=True, animations=True, materials=False, textures=False)
                staged = assets_in(stage)
                for kind, path in staged:
                    log("staged %s %s" % (kind, path))
                sk_src = first_mesh(stage, "SkeletalMesh")
                used = "interchange"
        if not sk_src:
            raise RuntimeError("no SkeletalMesh imported from " + fbx)
        mesh = unreal.load_asset(sk_src)
        height, extent, mn = skeletal_height_cm(mesh)
        scale = 1.0
        if height > 0 and abs(height - 175.0) / 175.0 > 0.08:
            scale = 175.0 / height
            log("robot height %.1f cm, reimporting with scale %.4f" % (height, scale))
            drop_dir(stage)
            eal.make_directory(stage)
            try:
                import_fbx_skeletal(fbx, stage, scale=scale)
            except Exception as e:
                log("scaled fbx-ui failed: %s" % e)
                import_interchange(fbx, stage, scale=scale, skeletal=True, animations=True, materials=False, textures=False)
            sk_src = first_mesh(stage, "SkeletalMesh")
            if not sk_src:
                raise RuntimeError("no SkeletalMesh after rescale")
            mesh = unreal.load_asset(sk_src)
            height, extent, mn = skeletal_height_cm(mesh)
            used = used + "-scaled"

        # rename mesh + skeleton out of staging
        skel_src = first_mesh(stage, "Skeleton")
        sk_dst = ROBOT + "/SK_RobotHumanoid"
        skel_dst = ROBOT + "/SK_RobotHumanoid_Skeleton"
        if eal.does_asset_exist(sk_dst):
            eal.delete_asset(sk_dst)
        eal.rename_asset(sk_src, sk_dst)
        if skel_src:
            if eal.does_asset_exist(skel_dst):
                eal.delete_asset(skel_dst)
            # If the skeleton was moved automatically with the mesh, skip
            if eal.does_asset_exist(skel_src):
                eal.rename_asset(skel_src, skel_dst)
        mesh = unreal.load_asset(sk_dst)
        # materials: slot 0 body, slot named Screen = face
        slots = list(mesh.get_editor_property("materials"))
        slot_info = []
        screen_index = None
        new_slots = []
        for i, s in enumerate(slots):
            slot_name = str(s.get_editor_property("material_slot_name"))
            slot_info.append({"index": i, "name": slot_name})
            mat = body_mi
            if slot_name.lower() == "screen" or "screen" in slot_name.lower():
                screen_index = i
                mat = default_face_asset
            new_slots.append(unreal.SkeletalMaterial(
                material_interface=mat,
                material_slot_name=s.get_editor_property("material_slot_name"),
            ))
        if new_slots:
            mesh.set_editor_property("materials", new_slots)
        try_set(mesh, "physics_asset", None)
        eal.save_asset(sk_dst)
        height, extent, mn = skeletal_height_cm(mesh)
        tris = triangle_count(mesh)
        log("SK_RobotHumanoid height=%.1f cm extent=(%.1f, %.1f, %.1f) tris=%s slots=%s screen=%s" % (
            height, extent[0], extent[1], extent[2], tris, slot_info, screen_index))
        info["skeletal_mesh"] = sk_dst
        info["skeleton"] = skel_dst if eal.does_asset_exist(skel_dst) else str(mesh.get_editor_property("skeleton").get_path_name())
        info["height_cm"] = round(height, 1)
        info["extent_cm"] = [round(v, 1) for v in extent]
        info["tris"] = tris
        info["slots"] = slot_info
        info["screen_slot_index"] = screen_index
        info["import"] = used
        info["scale"] = scale
        report["created"].append(sk_dst)
        report["sizes_cm"]["SK_RobotHumanoid"] = {
            "path": sk_dst,
            "height_cm": round(height, 1),
            "extent_cm": [round(v, 1) for v in extent],
            "target_height_cm": 175.0,
            "tris": tris,
        }

        # animations
        anims_dest = ROBOT + "/Anims"
        eal.make_directory(anims_dest)
        anims = {}
        remaining = [p for kind, p in assets_in(stage, "AnimSequence")]
        # some may already have been moved; also search ROBOT
        remaining += [p for kind, p in assets_in(ROBOT, "AnimSequence") if "/Anims/" not in p]
        seen = set()
        for src in remaining:
            if src in seen:
                continue
            seen.add(src)
            base = src.split("/")[-1]
            matched = None
            for key, (new_name, loop, desc) in ANIM_MAP.items():
                if key in base:
                    matched = (key, new_name, loop, desc)
                    break
            if not matched:
                note("unrecognised anim %s — left as-is in staging/root" % src)
                anims[base] = {"path": src, "original": base, "note": "unrecognised"}
                continue
            key, new_name, loop, desc = matched
            dst = anims_dest + "/" + new_name
            if src != dst:
                if eal.does_asset_exist(dst):
                    eal.delete_asset(dst)
                if eal.does_asset_exist(src):
                    eal.rename_asset(src, dst)
            anim = unreal.load_asset(dst)
            if anim:
                # looping is typically a playback choice; record it. Some UE versions have a flag.
                try_set(anim, "enable_root_motion", (new_name == "AS_Dying"))
                try_set(anim, "root_motion_root_lock", unreal.RootMotionRootLock.REF_POSE if new_name != "AS_Dying" else getattr(unreal.RootMotionRootLock, "NONE", None))
                eal.save_asset(dst)
            anims[new_name] = {
                "path": dst,
                "original": base,
                "clip": key,
                "loop": loop,
                "use": desc,
            }
            report["created"].append(dst)
            log("anim %s -> %s (%s)" % (base, new_name, desc))
        info["anims"] = anims

        # static GLB (A-pose prop, new path, do not overwrite SM_Robot)
        if os.path.isfile(glb):
            sm_stage = ROBOT + "/StageSM"
            source, size, err, sm_used, sm_scale = import_glb_scaled(glb, sm_stage, (102.5, 32.6, 175.0))
            # After Y-up conversion UE size should be ~ (102.5, 32.6, 175) — glTF was (1.025, 1.75, 0.326)
            # Wait: glTF (X=1.025, Y=1.75 height, Z=0.326) -> UE (X=102.5, Y=32.6, Z=175).
            sm_dst = ROBOT + "/SM_RobotHumanoid"
            sm_mesh = unreal.load_asset(source)
            # two slots: model + Screen
            nslots = len(sm_mesh.static_materials)
            for i in range(nslots):
                slot_name = ""
                try:
                    slot_name = str(sm_mesh.static_materials[i].material_slot_name)
                except Exception:
                    pass
                mat = default_face_asset if "screen" in slot_name.lower() else body_mi
                sm_mesh.set_material(i, mat)
            enable_nanite(sm_mesh)
            apply_collision(sm_mesh, "hull")
            if source != sm_dst:
                if eal.does_asset_exist(sm_dst):
                    eal.delete_asset(sm_dst)
                eal.rename_asset(source, sm_dst)
            eal.save_asset(sm_dst)
            sm_mesh = unreal.load_asset(sm_dst)
            size = box_size(sm_mesh)
            tris = triangle_count(sm_mesh)
            drop_dir(sm_stage)
            info["static_mesh"] = sm_dst
            info["static_size_cm"] = [round(size[0], 1), round(size[1], 1), round(size[2], 1)]
            info["static_tris"] = tris
            info["static_import"] = sm_used
            report["created"].append(sm_dst)
            report["sizes_cm"]["SM_RobotHumanoid"] = {
                "path": sm_dst,
                "size_cm": [round(size[0], 1), round(size[1], 1), round(size[2], 1)],
                "target_cm": [102.5, 32.6, 175.0],
                "tris": tris,
            }
            log("SM_RobotHumanoid size=(%.1f, %.1f, %.1f) tris=%s" % (size[0], size[1], size[2], tris))

        # IK Retargeter to the UE mannequin
        try:
            manny = unreal.load_asset(MANNY)
            if manny is None:
                raise RuntimeError("missing " + MANNY)
            mesh = unreal.load_asset(sk_dst)
            ik_manny, ok_m, chains_m = make_ik_rig("IK_Manny", ROBOT, manny)
            ik_bot, ok_b, chains_b = make_ik_rig("IK_RobotHumanoid", ROBOT, mesh)
            rtg_path, mapped = make_retargeter(ROBOT, ik_manny, ik_bot, manny, mesh)
            info["ik"] = {
                "manny_rig": ROBOT + "/IK_Manny",
                "robot_rig": ROBOT + "/IK_RobotHumanoid",
                "retargeter": rtg_path,
                "manny_ok": bool(ok_m),
                "robot_ok": bool(ok_b),
                "manny_chains": chains_m,
                "robot_chains": chains_b,
                "auto_map": mapped,
            }
            report["created"].extend([ROBOT + "/IK_Manny", ROBOT + "/IK_RobotHumanoid", rtg_path])
            note("IK Retargeter created at %s (auto_map=%s). Mixamo names vs mannequin may need a manual chain check." % (rtg_path, mapped))
        except Exception:
            info["ik"] = {"failed": traceback.format_exc()}
            note("IK Retargeter skipped: " + traceback.format_exc())

        drop_dir(stage)
        eal.save_directory(ROBOT, only_if_is_dirty=True, recursive=True)
    except Exception:
        fail("RobotHumanoid", traceback.format_exc())


def verify():
    log("==== verify ====")
    listing = []
    for folder, label in (
        (MESHES, "meshes"),
        (MESHES335, "meshes335"),
        (PROPS335, "props335"),
        (ROBOT, "robot"),
    ):
        if not eal.does_directory_exist(folder):
            continue
        for kind, path in assets_in(folder):
            rec = {"class": kind, "path": path}
            try:
                asset = unreal.load_asset(path)
                if kind == "StaticMesh":
                    s = box_size(asset)
                    rec["size_cm"] = [round(s[0], 1), round(s[1], 1), round(s[2], 1)]
                    rec["min_z"] = round(s[5], 2)
                    rec["tris"] = triangle_count(asset)
                    rec["materials"] = [str(m.material_interface.get_name()) if m.material_interface else None for m in asset.static_materials]
                elif kind == "SkeletalMesh":
                    h, ext, mn = skeletal_height_cm(asset)
                    rec["height_cm"] = round(h, 1)
                    rec["extent_cm"] = [round(v, 1) for v in ext]
                    rec["tris"] = triangle_count(asset)
                    rec["slots"] = [
                        {"index": i, "name": str(s.get_editor_property("material_slot_name")),
                         "material": str(s.get_editor_property("material_interface").get_name()) if s.get_editor_property("material_interface") else None}
                        for i, s in enumerate(asset.get_editor_property("materials"))
                    ]
                elif kind == "AnimSequence":
                    try:
                        rec["length_sec"] = float(asset.get_editor_property("sequence_length") or getattr(asset, "sequence_length", -1))
                    except Exception:
                        rec["length_sec"] = None
            except Exception as e:
                rec["error"] = str(e)
            listing.append(rec)
            log("VERIFY %s %s %s" % (kind, path, {k: rec[k] for k in rec if k not in ("path", "class")}))
    report["listing"] = listing
    # Confirm we did not overwrite old city meshes or SM_Robot
    for p in (MESHES + "SM_Robot", MESHES + "SM_Greenhouse", MESHES + "SM_Quarters",
              MESHES + "SM_Refinery", MESHES + "SM_HubPile"):
        if eal.does_asset_exist(p):
            report["untouched"].append(p)
            log("untouched %s" % p)


def write_report():
    report["notes"].append("Ramp deck is ~1.1 m (SM_DebrisRamp Z=116 cm). Gear_DrillControl must be lowered; it was seated for a 1.83 m deck.")
    try:
        with open(REPORT_PATH, "w", encoding="utf-8") as f:
            json.dump(report, f, indent=2)
        log("report written " + REPORT_PATH)
    except Exception as e:
        log("could not write report: %s" % e)
    # also next to the script
    alt = os.path.join(os.path.dirname(os.path.abspath(__file__)), "import_335_report.json")
    try:
        with open(alt, "w", encoding="utf-8") as f:
            json.dump(report, f, indent=2)
        log("report written " + alt)
    except Exception as e:
        log("could not write alt report: %s" % e)


def main():
    log("start catalogue=" + SRC)
    if not os.path.isdir(SRC):
        fail("catalogue", "missing " + SRC)
        write_report()
        return
    what = os.environ.get("MJ_335_WHAT", "all")
    log("MJ_335_WHAT=" + what)
    if what in ("all", "line1", "props"):
        import_line1()
    if what in ("all", "line2", "props"):
        import_line2()
    if what in ("all", "line2b", "props"):
        import_line2b()
        import_ground2k()
    if what in ("ground",):
        import_ground2k()
    if what in ("all", "robot"):
        import_robot()
    verify()
    write_report()
    log("done created=%d replaced=%d failed=%d" % (len(report["created"]), len(report["replaced"]), len(report["failed"])))


if __name__ == "__main__":
    try:
        main()
    except Exception:
        fail("fatal", traceback.format_exc())
        write_report()
        raise
