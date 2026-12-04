# Imports the jam assets into the Unreal project. Run with the editor closed:
#   UnrealEditor-Cmd.exe <Project>\MegaJam2026.uproject -run=pythonscript -script=<Project>\Outils\import_assets.py
# - every GLB of Catalogue_GameJam -> /Game/Site/Meshes/<name> (complex collision used as simple); its materials
#   and textures go to the shared library /Game/Site/Shared (share_materials.py), not one copy per model
# - every WAV of Catalogue_GameJam/Audio -> /Game/Audio/<name> (loops flagged)
# - an empty map /Game/Maps/Site (the game mode builds the site at run time from Content/Data/Site.json)
import os
import sys
import unreal

PROJECT = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
CATALOGUE = os.path.normpath(os.path.join(PROJECT, "..", "Catalogue_GameJam"))
ONLY = [a for a in os.environ.get("MJ_ONLY", "").split(",") if a]

asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
registry = unreal.AssetRegistryHelpers.get_asset_registry()
eal = unreal.EditorAssetLibrary


def log(msg):
    unreal.log("[MJ import] " + msg)


def import_file(path, destination):
    task = unreal.AssetImportTask()
    task.filename = path
    task.destination_path = destination
    task.automated = True
    task.replace_existing = True
    task.save = True
    asset_tools.import_asset_tasks([task])
    return task


def import_meshes():
    for folder in ("Places", "Vehicles", "Props"):
        directory = os.path.join(CATALOGUE, folder)
        if not os.path.isdir(directory):
            continue
        for name in sorted(os.listdir(directory)):
            if not name.lower().endswith(".glb"):
                continue
            base = os.path.splitext(name)[0]
            if ONLY and base not in ONLY:
                continue
            staging = "/Game/Site/Import/" + base
            import_file(os.path.join(directory, name), staging)
            meshes = [a for a in registry.get_assets_by_path(staging, recursive=True)
                      if str(a.asset_class_path.asset_name) == "StaticMesh"]
            if not meshes:
                log("NO MESH for " + base)
                continue
            if len(meshes) > 1:
                log("several meshes for %s: %s" % (base, [str(m.asset_name) for m in meshes]))
            source = str(meshes[0].package_name)
            target = "/Game/Site/Meshes/" + base
            if source != target:
                if eal.does_asset_exist(target):
                    eal.delete_asset(target)
                eal.rename_asset(source, target)
            mesh = unreal.load_asset(target)
            body = mesh.get_editor_property("body_setup")
            body.set_editor_property("collision_trace_flag", unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
            box = mesh.get_bounding_box()
            log("%s  min=(%.0f, %.0f, %.0f) max=(%.0f, %.0f, %.0f)  materials=%d" % (
                base, box.min.x, box.min.y, box.min.z, box.max.x, box.max.y, box.max.z, len(mesh.static_materials)))
            eal.save_asset(target)
    eal.save_directory("/Game/Site", only_if_is_dirty=True, recursive=True)
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import share_materials
    if share_materials.share():
        share_materials.check()


def import_audio():
    directory = os.path.join(CATALOGUE, "Audio")
    loops = ("_Loop", "A_Music_Menu", "A_Amb_Mars", "A_Radio_Static", "A_Robot_Work", "A_Amb_Hub", "A_Amb_Electric",
             "A_Amb_Machines", "A_Helmet_Whistle", "A_Truck_Road", "A_Truck_Reverse",
             "A_Music_Title", "A_Music_Report", "A_Launch_Rumble")
    for name in sorted(os.listdir(directory)):
        if not name.lower().endswith(".wav"):
            continue
        base = os.path.splitext(name)[0]
        if ONLY and base not in ONLY:
            continue
        import_file(os.path.join(directory, name), "/Game/Audio")
        sound = unreal.load_asset("/Game/Audio/" + base)
        if not sound:
            log("NO SOUND for " + base)
            continue
        sound.set_editor_property("looping", any(tag in base for tag in loops))
        eal.save_asset("/Game/Audio/" + base)
        log("%s  looping=%s" % (base, sound.get_editor_property("looping")))


def make_map():
    path = "/Game/Maps/Site"
    if eal.does_asset_exist(path):
        log("map exists")
        return
    subsystem = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    ok = subsystem.new_level(path)
    log("map created: %s" % ok)
    subsystem.save_current_level()


what = os.environ.get("MJ_WHAT", "map,audio,meshes").split(",")
if "map" in what:
    make_map()
if "audio" in what:
    import_audio()
if "meshes" in what:
    import_meshes()
log("done")
