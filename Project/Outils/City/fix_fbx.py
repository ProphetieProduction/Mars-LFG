# Re-exports a drop FBX through Blender, cleaned: loose edges and points removed, triangulated, same axes and units.
# Usage: blender -b --factory-startup --python fix_fbx.py -- <in.fbx> <out.fbx>
import sys
import bpy
args = sys.argv[sys.argv.index("--") + 1:]
src, dst = args[0], args[1]
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=src)
for ob in bpy.context.scene.objects:
    if ob.type != "MESH":
        continue
    bpy.context.view_layer.objects.active = ob
    ob.select_set(True)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="DESELECT")
    bpy.ops.mesh.select_loose()
    bpy.ops.mesh.delete(type="VERT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.mesh.quads_convert_to_tris()
    bpy.ops.object.mode_set(mode="OBJECT")
    print("FIXED", ob.name, len(ob.data.polygons), "tris")
bpy.ops.export_scene.fbx(filepath=dst, use_selection=False, apply_unit_scale=True, mesh_smooth_type="FACE")
