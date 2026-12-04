# Brief 3.35, city kits and buildings from Rodin (27 GLBs, already decimated and scaled on the box: origin at base
# centre, Z up, metres; kits about 3 m long, buildings at their real size).
# Sources: Docs/Art/Import/City335/SM_City_<type>_<kit|final>.glb  ->  /Game/Art/City/<type>_<state>/SM_City_<type>_<state>
# Same GLB path as import_assets.py (Interchange). Untextured Rodin "base" exports get one shared clay material
# (kit or final); the greenhouse kit keeps its own PBR textures.
# Run with the editor closed:
#   UnrealEditor-Cmd.exe <uproject> -run=pythonscript -script=<Project>/Outils/City/import_city_rodin.py
import os
import unreal

PROJECT = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
SRC = os.path.normpath(os.path.join(PROJECT, "..", "Docs", "Art", "Import", "City335"))
ROOT = "/Game/Art/City"
GLTF_PARENT = "/InterchangeAssets/gltf/MaterialInstances/MI_Default_Opaque_DS.MI_Default_Opaque_DS"
ONLY = [a for a in os.environ.get("MJ_ONLY", "").split(",") if a]

tools = unreal.AssetToolsHelpers.get_asset_tools()
eal = unreal.EditorAssetLibrary
reg = unreal.AssetRegistryHelpers.get_asset_registry()
mel = unreal.MaterialEditingLibrary


def log(msg):
    unreal.log("[MJ city import] " + msg)


def clay(name, colour):
    path = ROOT + "/Shared/" + name
    if eal.does_asset_exist(path):
        mi = unreal.load_asset(path)
    else:
        mi = tools.create_asset(name, ROOT + "/Shared", unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    mel.set_material_instance_parent(mi, unreal.load_asset(GLTF_PARENT))
    ok = mel.set_material_instance_vector_parameter_value(mi, "BaseColorFactor", unreal.LinearColor(*colour))
    mel.set_material_instance_scalar_parameter_value(mi, "RoughnessFactor", 0.82)
    mel.set_material_instance_scalar_parameter_value(mi, "MetallicFactor", 0.12)
    mel.update_material_instance(mi)
    eal.save_asset(path)
    log("clay %s colour param ok=%s" % (name, ok))
    return mi


def run():
    kit_mi = clay("MI_City_Clay_Kit", (0.26, 0.23, 0.20, 1.0))
    final_mi = clay("MI_City_Clay_Final", (0.58, 0.53, 0.48, 1.0))
    done = 0
    for fn in sorted(os.listdir(SRC)):
        if not fn.lower().endswith(".glb"):
            continue
        base = os.path.splitext(fn)[0]              # SM_City_reactor_final
        key = base[len("SM_City_"):]                # reactor_final
        if ONLY and key not in ONLY:
            continue
        folder = ROOT + "/" + key
        if eal.does_directory_exist(folder):
            eal.delete_directory(folder)
        t = unreal.AssetImportTask()
        t.filename = os.path.join(SRC, fn)
        t.destination_path = folder
        t.automated = True
        t.replace_existing = True
        t.save = False
        tools.import_asset_tasks([t])
        meshes = [str(a.package_name) for a in reg.get_assets_by_path(folder, recursive=True)
                  if str(a.asset_class_path.asset_name) == "StaticMesh"]
        if not meshes:
            log("NO MESH for " + base)
            continue
        target = folder + "/" + base
        if meshes[0] != target:
            eal.rename_asset(meshes[0], target)
        mesh = unreal.load_asset(target)
        has_tex = any(str(a.asset_class_path.asset_name) == "Texture2D" for a in reg.get_assets_by_path(folder, recursive=True))
        if not has_tex:
            mi = kit_mi if key.endswith("_kit") else final_mi
            for i in range(len(mesh.static_materials)):
                mesh.set_material(i, mi)
        else:
            for a in reg.get_assets_by_path(folder, recursive=True):
                if str(a.asset_class_path.asset_name) == "Texture2D":
                    tex = unreal.load_asset(str(a.package_name))
                    tex.set_editor_property("max_texture_size", 2048)
        nanite = mesh.get_editor_property("nanite_settings")
        # Off: the glTF parent material (an engine plugin asset) has no Nanite usage flag, so a Nanite mesh
        # would draw with the default material in game. 40k triangles do not need Nanite.
        nanite.enabled = False
        mesh.set_editor_property("nanite_settings", nanite)
        sml = unreal.EditorStaticMeshLibrary
        sml.remove_collisions(mesh)
        sml.add_simple_collisions(mesh, unreal.ScriptingCollisionShapeType.BOX)
        eal.save_directory(folder, only_if_is_dirty=False, recursive=True)
        b = mesh.get_bounding_box()
        log("%s textured=%s min=(%.0f, %.0f, %.0f) max=(%.0f, %.0f, %.0f)" % (target, has_tex, b.min.x, b.min.y, b.min.z, b.max.x, b.max.y, b.max.z))
        done += 1
    log("DONE %d meshes" % done)


run()
