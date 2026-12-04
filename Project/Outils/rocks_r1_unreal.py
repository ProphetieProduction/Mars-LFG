# R1 rocks, the Unreal side (run in the open editor: py "<Project>/Outils/rocks_r1_unreal.py", or import it).
# - materials(): why the rocks were grey. Every Rodin rock material is an instance of the engine's glTF master
#   (/InterchangeAssets/gltf/M_Default), which is not flagged for instanced static meshes. The rocks are drawn
#   as HISM (MJPlaceBakedRocks), so Unreal fell back to the default grey material in game ("missing usage flag
#   InstancedStaticMeshes" in the log). Fix: a project copy of that master, M_RodinPBR, with the instanced and
#   Nanite usages, and the two glTF parents (MI_RodinPBR, MI_RodinPBR_DS) under it; every rock material instance
#   in /Game/Site/Rocks is reparented. Textures and parameters are untouched. Safe to run again.
# - export_verts(): every rock mesh's vertices (cm, local) to %TEMP%/rock_verts.json for rocks_r1.py.
# - check(): traces the real landscape under the bottom of every 4th rock of Rocks_baked.json.
import json, os
import unreal

eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary
reg = unreal.AssetRegistryHelpers.get_asset_registry()
SHARED = "/Game/Site/Shared/Materials/"
GLTF = "/InterchangeAssets/gltf/"
TEMP = os.environ.get("TEMP", ".")


def log(msg):
    unreal.log("[MJ R1 rocks] " + msg)


def materials():
    if eal.does_asset_exist(SHARED + "M_RodinPBR"):
        master = unreal.load_asset(SHARED + "M_RodinPBR")
    else:
        master = eal.duplicate_asset(GLTF + "M_Default", SHARED + "M_RodinPBR")
    master.set_editor_property("used_with_instanced_static_meshes", True)
    master.set_editor_property("used_with_nanite", True)
    mel.recompile_material(master)
    eal.save_loaded_asset(master)
    parents = {}
    for src, dst in (("MI_Default_Opaque", "MI_RodinPBR"), ("MI_Default_Opaque_DS", "MI_RodinPBR_DS")):
        path = SHARED + dst
        mi = unreal.load_asset(path) if eal.does_asset_exist(path) else eal.duplicate_asset(GLTF + "MaterialInstances/" + src, path)
        mel.set_material_instance_parent(mi, master)
        mel.update_material_instance(mi)
        eal.save_loaded_asset(mi)
        parents[GLTF + "MaterialInstances/%s.%s" % (src, src)] = mi
    n = 0
    for a in reg.get_assets_by_path("/Game/Site/Rocks", recursive=True):
        if str(a.asset_class_path.asset_name) != "MaterialInstanceConstant":
            continue
        mi = unreal.load_asset(str(a.package_name))
        parent = mi.get_editor_property("parent")
        new = parents.get(parent.get_path_name() if parent else "")
        if new is None:
            continue
        mel.set_material_instance_parent(mi, new)
        mel.update_material_instance(mi)
        eal.save_loaded_asset(mi)
        n += 1
    log("M_RodinPBR ready, %d rock material instances reparented" % n)


def rock_names():
    names = ["SM_Rock_A", "SM_Rock_B", "SM_Rock_C", "SM_Rock_Block", "SM_Rock_Boulder", "SM_Rock_Layered", "SM_Rock_Slab",
             "SM_Rock_Pebble", "SM_Rock_Shard", "SM_Rock_Ventifact"]
    for b in ("A", "B", "C", "Block", "Boulder", "Layered", "Slab"):
        names += ["SM_Rock_%s_Broken_%02d" % (b, i) for i in (1, 2, 3)]
        names += ["SM_Rock_%s_Chip_%02d" % (b, i) for i in range(1, 4 if b in ("C", "Boulder") else 3)]
    return names


def export_verts():
    out = {}
    for n in rock_names():
        m = unreal.load_asset("/Game/Site/Meshes/" + n)
        if not m:
            continue
        d = m.get_static_mesh_description(0)
        pts = []
        for i in range(d.get_vertex_count()):
            v = d.get_vertex_position(unreal.VertexID(i))
            pts.append([round(v.x, 2), round(v.y, 2), round(v.z, 2)])
        b = m.get_bounding_box()
        out[n] = {"n": len(pts), "pts": pts, "min": [b.min.x, b.min.y, b.min.z], "max": [b.max.x, b.max.y, b.max.z]}
    path = os.path.join(TEMP, "rock_verts.json")
    with open(path, "w") as f:
        json.dump(out, f)
    log("%d meshes -> %s" % (len(out), path))


def check(step=4):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    data = json.load(open(os.path.join(unreal.Paths.project_content_dir(), "Data", "Rocks_baked.json")))

    def ground(x, y):
        hit = unreal.SystemLibrary.line_trace_single(world, unreal.Vector(x, y, 40000), unreal.Vector(x, y, -40000),
                                                     unreal.TraceTypeQuery.TRACE_TYPE_QUERY1, False, [], unreal.DrawDebugTrace.NONE, True)
        return hit.to_tuple()[5].z
    verts, worst, floating = {}, 0.0, 0
    rocks = data["rocks"][::step]
    for r in rocks:
        n = r["m"]
        if n not in verts:
            d = unreal.load_asset("/Game/Site/Meshes/" + n).get_static_mesh_description(0)
            c = d.get_vertex_count()
            verts[n] = [d.get_vertex_position(unreal.VertexID(k)) for k in range(0, c, max(1, c // 600))]
        xf = unreal.Transform(unreal.Vector(r["x"] * 100, r["y"] * 100, r["z"] * 100),
                              unreal.Rotator(roll=r["r"], pitch=r["p"], yaw=r["yaw"]), unreal.Vector(r["sx"], r["sy"], r["sz"]))
        w = [xf.transform_location(v) for v in verts[n]]
        zmin = min(p.z for p in w)
        h = max(p.z for p in w) - zmin
        bottom = [p for p in w if p.z < zmin + 0.06 * h]
        gap = max(p.z - ground(p.x, p.y) for p in bottom[::max(1, len(bottom) // 20)])
        worst = max(worst, gap)
        floating += gap > 1.0
    log("checked %d rocks: %d with a bottom corner more than 1 cm above the ground, worst %.1f cm" % (len(rocks), floating, worst))
    return floating, worst


if __name__ == "__main__":
    materials()
