"""Re-export Tripo's rigged suit for Unreal: real height, transforms applied, as GLB (metres, which Unreal converts reliably).

    blender -b --factory-startup --python Project/Outils/Suit/clean_suit.py

Reads Source/SK_Suit.fbx (Tripo export, 0.977 m tall; its FBX units leave Unreal with bones a hundred times too small)
and writes Source/SK_Suit_UE.glb, 1.76 m tall, mesh and skin only (the maps are imported apart by import_suit.py).
"""
import os
import bpy

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "Source", "SK_Suit.fbx")
OUT = os.path.join(HERE, "Source", "SK_Suit_UE.glb")
HEIGHT = 1.76

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=SRC)
arm = next(o for o in bpy.data.objects if o.type == "ARMATURE")
meshes = [o for o in bpy.data.objects if o.type == "MESH"]
k = HEIGHT / max(o.dimensions.z for o in meshes)
arm.scale = [s * k for s in arm.scale]
bpy.context.view_layer.update()

bpy.ops.object.select_all(action="SELECT")
bpy.context.view_layer.objects.active = arm
bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)
for o in meshes:
    print("mesh", o.name, "dims", tuple(round(d, 3) for d in o.dimensions))
print("pelvis z", round((arm.matrix_world @ arm.data.bones["pelvis"].head_local).z, 3),
      "head z", round((arm.matrix_world @ arm.data.bones["head"].head_local).z, 3))

bpy.ops.export_scene.gltf(
    filepath=OUT, export_format="GLB", use_selection=False, export_materials="NONE",
    export_animations=False, export_skins=True, export_def_bones=True, export_yup=True)
print("written", OUT)
