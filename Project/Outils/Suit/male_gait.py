# Elias walks like a man: the engine's male walk and run, retargeted onto the suit, take the forward samples of his
# blend space. Run with the editor closed, with the engine's MoverExamples content mounted (it holds them):
#   UnrealEditor-Cmd.exe <Project>\MegaJam2026.uproject -run=pythonscript -script=<Project>\Outils\Suit\male_gait.py "-EnablePlugins=Mover,MoverExamples"
# Why: the third-person template's walk and jog cycles are the female mannequin's (MF_Unarmed_*); only its idle,
# jump and landing are male (MM_*). UE 5.9 ships a male forward walk and run (MM_Walk_Fwd, MM_Run_Fwd) with its
# MoverExamples plugin, but no male sidestep or backward walk: those samples stay as they are.
# Uses the suit's retargeter made by import_suit.py (RTG_MannyToSuit). The plugin stays off in the game: only the
# retargeted copies (/Game/Characters/Suit/Anims/MM_*_Fwd_Suit) are used.
import unreal

DEST = "/Game/Characters/Suit"
MOVER = "/MoverExamples/Characters/Mannequins"
SOURCES = {"MM_Walk_Fwd": MOVER + "/Animations/Manny/MM_Walk_Fwd", "MM_Run_Fwd": MOVER + "/Animations/Manny/MM_Run_Fwd"}
BLEND_SPACE = DEST + "/Anims/BS_Idle_Walk_Run_Suit"
# The engine's own male blend space puts the walk at 231 cm/s and the run at 500. Elias's samples sit at 300 and 600:
# played that much faster so the boots keep pace with the ground.
RATE = {"MM_Walk_Fwd": 300.0 / 231.0, "MM_Run_Fwd": 600.0 / 500.0}

eal = unreal.EditorAssetLibrary
registry = unreal.AssetRegistryHelpers.get_asset_registry()


def log(msg):
    unreal.log_warning("[MJ gait] " + msg)


registry.scan_paths_synchronous(["/MoverExamples"], True)  # a commandlet does not scan plugin content by itself
source_mesh = unreal.load_asset(MOVER + "/Meshes/SKM_Manny_Simple")
suit = unreal.load_asset(DEST + "/SKM_Suit")
rtg = unreal.load_asset(DEST + "/RTG_MannyToSuit")
log("source mesh %s, suit %s, retargeter %s" % (bool(source_mesh), bool(suit), bool(rtg)))

inputs = unreal.IKRetargetBatchOperationInputs()
inputs.set_editor_property("assets_to_retarget", [registry.get_asset_by_object_path(p + "." + n) for n, p in SOURCES.items()])
inputs.set_editor_property("source_mesh", source_mesh)
inputs.set_editor_property("target_mesh", suit)
inputs.set_editor_property("ik_retarget_asset", rtg)
inputs.set_editor_property("suffix", "_Suit")
inputs.set_editor_property("target_path", DEST + "/Anims")
inputs.set_editor_property("use_source_path", False)
inputs.set_editor_property("include_referenced_assets", False)
inputs.set_editor_property("overwrite_existing_files", True)
for r in unreal.IKRetargetBatchOperation.run_batch_retarget_with_results(inputs):
    log("retarget %s -> %s %s %s" % (r.source_asset.asset_name, r.retargeted_asset.package_name, r.status, r.reason))

male = {n: unreal.load_asset("%s/Anims/%s_Suit" % (DEST, n)) for n in SOURCES}
log("retargeted: %s" % {n: bool(a) for n, a in male.items()})

# Forward and the two forward diagonals: walk at 300, run at 600. Sideways and backward keep theirs.
bs = unreal.load_asset(BLEND_SPACE)
samples = list(bs.get_editor_property("sample_data"))
swapped = 0
for s in samples:
    v = s.get_editor_property("sample_value")
    if abs(v.x) <= 45.0 and v.y > 0.0:
        name = "MM_Walk_Fwd" if v.y <= 300.0 else "MM_Run_Fwd"
        if male[name]:
            s.set_editor_property("animation", male[name])
            s.set_editor_property("rate_scale", RATE[name])
            swapped += 1
bs.set_editor_property("sample_data", samples)
eal.save_asset(BLEND_SPACE)
for s in unreal.load_asset(BLEND_SPACE).get_editor_property("sample_data"):
    v = s.get_editor_property("sample_value")
    log("sample (%.0f, %.0f) %s x%.2f" % (v.x, v.y, s.get_editor_property("animation").get_name(), s.get_editor_property("rate_scale")))
log("forward samples now male: %d" % swapped)
eal.save_directory(DEST + "/Anims", only_if_is_dirty=True, recursive=True)
