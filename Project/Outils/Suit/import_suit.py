# Imports the player's suit (Tripo, rigged on the UE5 mannequin bone names) into Unreal. Run with the editor closed:
#   UnrealEditor-Cmd.exe <Project>\MegaJam2026.uproject -run=pythonscript -script=<Project>\Outils\Suit\import_suit.py
# - Outils/Suit/Source/SK_Suit_UE.glb (Tripo's export, made clean by clean_suit.py) -> /Game/Characters/Suit/SKM_Suit,
#   on its own skeleton, 1.76 m tall.
# - its four 2K maps -> T_Suit_*, and a material M_Suit that uses them.
# - the mannequin's walk / run / jump (ABP_Unarmed and what it uses) retargeted onto it -> /Game/Characters/Suit/Anims,
#   names ending in _Suit. Tripo's bones carry the mannequin's names but not its bone axes, so the mannequin's
#   animations cannot drive it directly: an IK Retargeter (IK_Manny -> IK_Suit, RTG_MannyToSuit) makes the copies.
import os
import unreal

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "Source")
DEST = "/Game/Characters/Suit"
MANNY = "/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple"
ABP = "/Game/Characters/Mannequins/Anims/Unarmed/ABP_Unarmed"

asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary
registry = unreal.AssetRegistryHelpers.get_asset_registry()


def log(msg):
    unreal.log_warning("[MJ suit] " + msg)       # a warning, so it shows in the commandlet's output


def run(task):
    asset_tools.import_asset_tasks([task])
    log("imported %s -> %s" % (os.path.basename(task.filename), list(task.imported_object_paths)))


textures = {}
for name in ("BaseColor", "Normal", "Roughness", "Metallic"):
    task = unreal.AssetImportTask()
    task.filename = os.path.join(SRC, "T_Suit_%s.jpg" % name)
    task.destination_path = DEST
    task.destination_name = "T_Suit_" + name
    task.automated = True
    task.replace_existing = True
    task.save = True
    run(task)
    tex = unreal.load_asset("%s/T_Suit_%s" % (DEST, name))
    if name == "Normal":
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
        tex.set_editor_property("srgb", False)
    elif name != "BaseColor":
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_MASKS)
        tex.set_editor_property("srgb", False)
    eal.save_asset(tex.get_path_name())
    textures[name] = tex

# Material: the four maps, nothing more.
mat_path = DEST + "/M_Suit"
if eal.does_asset_exist(mat_path):
    eal.delete_asset(mat_path)
mat = asset_tools.create_asset("M_Suit", DEST, unreal.Material, unreal.MaterialFactoryNew())
mat.set_editor_property("used_with_skeletal_mesh", True)   # without it the game draws the default material
slots = {
    "BaseColor": (unreal.MaterialProperty.MP_BASE_COLOR, unreal.MaterialSamplerType.SAMPLERTYPE_COLOR, "RGB"),
    "Normal": (unreal.MaterialProperty.MP_NORMAL, unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL, "RGB"),
    "Roughness": (unreal.MaterialProperty.MP_ROUGHNESS, unreal.MaterialSamplerType.SAMPLERTYPE_MASKS, "R"),
    "Metallic": (unreal.MaterialProperty.MP_METALLIC, unreal.MaterialSamplerType.SAMPLERTYPE_MASKS, "R"),
}
for i, (name, (prop, sampler, out)) in enumerate(slots.items()):
    node = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSample, -420, -200 + i * 260)
    node.set_editor_property("texture", textures[name])
    node.set_editor_property("sampler_type", sampler)
    mel.connect_material_property(node, out, prop)
mel.recompile_material(mat)
eal.save_asset(mat_path)
log("material " + mat_path)

# The skeletal mesh, on its own skeleton (SKM_Suit_Skeleton). Imported in a staging folder, then renamed.
# Run on a clean folder: delete SKM_Suit*, IK_*, RTG_* and Anims/ on disk first (a reimport keeps old settings,
# and the anim copies cannot be deleted from here once loaded).
STAGE = DEST + "/Import"
if eal.does_directory_exist(STAGE):
    eal.delete_directory(STAGE)
task = unreal.AssetImportTask()
task.filename = os.path.join(SRC, "SK_Suit_UE.glb")
task.destination_path = STAGE
task.automated = True
task.replace_existing = True
task.save = True
run(task)
mesh = None
for a in registry.get_assets_by_path(STAGE, recursive=True):
    kind = str(a.asset_class_path.asset_name)
    log("staged %s %s" % (kind, a.package_name))
    if kind == "SkeletalMesh":
        eal.rename_asset(str(a.package_name), DEST + "/SKM_Suit")
    elif kind == "Skeleton":
        eal.rename_asset(str(a.package_name), DEST + "/SKM_Suit_Skeleton")
eal.delete_directory(STAGE)

mesh = unreal.load_asset(DEST + "/SKM_Suit")
if mesh is None:
    log("NO MESH")
else:
    skel = mesh.get_editor_property("skeleton")
    box = mesh.get_bounds().box_extent
    log("SKM_Suit skeleton=%s extent=(%.0f, %.0f, %.0f)" % (skel.get_path_name() if skel else None, box.x, box.y, box.z))


# Retarget: an IK rig per skeleton (the engine's automatic retarget definition), a retargeter between them.
def make_ik_rig(name, skeletal_mesh):
    rig = asset_tools.create_asset(name, DEST, unreal.IKRigDefinition, unreal.IKRigDefinitionFactory())
    ctrl = unreal.IKRigController.get_controller(rig)
    ctrl.set_skeletal_mesh(skeletal_mesh)
    ok = ctrl.apply_auto_generated_retarget_definition()
    log("%s auto retarget definition: %s, chains=%d" % (name, ok, len(ctrl.get_retarget_chains())))
    eal.save_asset(rig.get_path_name())
    return rig


manny = unreal.load_asset(MANNY)
if mesh is not None:
    ik_manny = make_ik_rig("IK_Manny", manny)
    ik_suit = make_ik_rig("IK_Suit", mesh)
    rtg = asset_tools.create_asset("RTG_MannyToSuit", DEST, unreal.IKRetargeter, unreal.IKRetargetFactory())
    rc = unreal.IKRetargeterController.get_controller(rtg)
    S, T = unreal.RetargetSourceOrTarget.SOURCE, unreal.RetargetSourceOrTarget.TARGET
    rc.set_ik_rig(S, ik_manny)
    rc.set_ik_rig(T, ik_suit)
    rc.set_preview_mesh(S, manny)
    rc.set_preview_mesh(T, mesh)
    rc.add_default_ops()
    rc.assign_ik_rig_to_all_ops(S, ik_manny)
    rc.assign_ik_rig_to_all_ops(T, ik_suit)
    rc.auto_map_chains(unreal.AutoMapChainType.EXACT, True)
    # The suit was rigged arms down, the mannequin stands in an A pose: line the suit's bones up with it.
    rc.auto_align_all_bones(T)
    eal.save_asset(rtg.get_path_name())

    inputs = unreal.IKRetargetBatchOperationInputs()
    inputs.set_editor_property("assets_to_retarget", [registry.get_asset_by_object_path(ABP + ".ABP_Unarmed")])
    inputs.set_editor_property("source_mesh", manny)
    inputs.set_editor_property("target_mesh", mesh)
    inputs.set_editor_property("ik_retarget_asset", rtg)
    inputs.set_editor_property("suffix", "_Suit")
    inputs.set_editor_property("target_path", DEST + "/Anims")
    inputs.set_editor_property("use_source_path", False)
    inputs.set_editor_property("include_referenced_assets", True)
    inputs.set_editor_property("overwrite_existing_files", True)
    for r in unreal.IKRetargetBatchOperation.run_batch_retarget_with_results(inputs):
        log("retarget %s -> %s %s %s" % (r.source_asset.asset_name, r.retargeted_asset.package_name,
                                        r.status, r.reason))

    # Last, once nothing else touches the mesh: its material (new slot structs, so the change sticks) and no
    # physics asset (the one the import made went with the staging folder; the body needs none).
    mesh = unreal.load_asset(DEST + "/SKM_Suit")
    mesh.set_editor_property("materials", [
        unreal.SkeletalMaterial(material_interface=mat, material_slot_name=s.get_editor_property("material_slot_name"))
        for s in mesh.get_editor_property("materials")])
    mesh.set_editor_property("physics_asset", None)
    eal.save_asset(DEST + "/SKM_Suit")
    log("SKM_Suit materials %s" % [s.get_editor_property("material_interface").get_name()
                                   for s in unreal.load_asset(DEST + "/SKM_Suit").get_editor_property("materials")])
eal.save_directory(DEST, only_if_is_dirty=True, recursive=True)
