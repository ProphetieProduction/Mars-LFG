# Brief 3.35, the art team's 15 textured game props (Rodin), decimated and scaled on the box (base centre, Z up, metres).
# Sources: Docs/Art/Import/Game15/SM_G15_<name>.glb  ->  /Game/Art/Props/Game15/<name>/SM_G15_<name>
# Same GLB path as import_assets.py (Interchange): each keeps its own glTF material and its 3 textures (2K cap).
# Nanite off: the glTF parent material (engine plugin) has no Nanite usage flag. Box collision on every mesh;
# Content/Data/Props15.json turns it off at run time for the tiny ones.
# Run with the editor closed:
#   UnrealEditor-Cmd.exe <uproject> -run=pythonscript -script=<Project>/Outils/City/import_game15.py
import os
import unreal

PROJECT = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
SRC = os.path.normpath(os.path.join(PROJECT, "..", "Docs", "Art", "Import", "Game15"))
ROOT = "/Game/Art/Props/Game15"
ONLY = [a for a in os.environ.get("MJ_ONLY", "").split(",") if a]

tools = unreal.AssetToolsHelpers.get_asset_tools()
eal = unreal.EditorAssetLibrary
reg = unreal.AssetRegistryHelpers.get_asset_registry()


def log(msg):
    unreal.log("[MJ game15 import] " + msg)


def run():
    done = 0
    for fn in sorted(os.listdir(SRC)):
        if not fn.lower().endswith(".glb"):
            continue
        base = os.path.splitext(fn)[0]          # SM_G15_drop_pod
        key = base[len("SM_G15_"):]             # drop_pod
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
        assets = reg.get_assets_by_path(folder, recursive=True)
        meshes = [str(a.package_name) for a in assets if str(a.asset_class_path.asset_name) == "StaticMesh"]
        if not meshes:
            log("NO MESH for " + base)
            continue
        target = folder + "/" + base
        if meshes[0] != target:
            eal.rename_asset(meshes[0], target)
        mesh = unreal.load_asset(target)
        textures = 0
        for a in reg.get_assets_by_path(folder, recursive=True):
            if str(a.asset_class_path.asset_name) == "Texture2D":
                tex = unreal.load_asset(str(a.package_name))
                tex.set_editor_property("max_texture_size", 2048)
                textures += 1
        nanite = mesh.get_editor_property("nanite_settings")
        nanite.enabled = False
        mesh.set_editor_property("nanite_settings", nanite)
        sml = unreal.EditorStaticMeshLibrary
        sml.remove_collisions(mesh)
        sml.add_simple_collisions(mesh, unreal.ScriptingCollisionShapeType.BOX)
        eal.save_directory(folder, only_if_is_dirty=False, recursive=True)
        b = mesh.get_bounding_box()
        log("%s textures=%d materials=%d min=(%.0f, %.0f, %.0f) max=(%.0f, %.0f, %.0f)" % (
            target, textures, len(mesh.static_materials), b.min.x, b.min.y, b.min.z, b.max.x, b.max.y, b.max.z))
        done += 1
    log("DONE %d meshes" % done)


run()
