# R6 city materials, the Unreal side (run in the open editor: py "<Project>/Outils/r6_unreal.py").
# Why the city looks like clay: many building and prop materials, and a few shared ones, are
# missing the Nanite usage flag, so Unreal falls back to the default grey material in game.
# Same family of bug as R1 (rocks were missing InstancedStaticMeshes).
# This script:
# - lists every material under the city / Props335 / shared / Fx / mesh folders, and every
#   material used by static meshes there, with parent, blend mode, and usage flags
# - sets used_with_nanite on project parent Materials whose blend is opaque or masked
# - reparents instances that still use the engine glTF master (/InterchangeAssets/gltf/M_Default
#   or its MI_Default_Opaque / MI_Default_Opaque_DS) onto M_RodinPBR / MI_RodinPBR (R1)
# - does not flip Nanite on translucent or additive materials (M_Glass, M_Glow, ghosts)
# Safe to run again. Writes %TEMP%/r6_report.txt.

import os
import unreal

eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary
reg = unreal.AssetRegistryHelpers.get_asset_registry()

TEMP = os.environ.get("TEMP", ".")
REPORT = os.path.join(TEMP, "r6_report.txt")
SHARED = "/Game/Site/Shared/Materials/"
RODIN = SHARED + "M_RodinPBR"
RODIN_MI = SHARED + "MI_RodinPBR"
RODIN_MI_DS = SHARED + "MI_RodinPBR_DS"
GLTF = "/InterchangeAssets/gltf/"

SCAN = [
    "/Game/Site/Props335",
    "/Game/Art/City",
    "/Game/Site/Shared/Materials",
    "/Game/Site/Fx",
    "/Game/Site/Meshes",
    "/Game/Site/Props",
]

MAT_CLASSES = {"Material", "MaterialInstanceConstant", "MaterialInstance"}
MESH_CLASSES = {"StaticMesh"}
# Only the opaque glTF instances. Do not include MI_Default_Blend* (that's M_Glass):
# walking to root M_Default would otherwise reparent translucent glass onto an opaque parent.
GLTF_PARENTS = {
    GLTF + "MaterialInstances/MI_Default_Opaque.MI_Default_Opaque",
    GLTF + "MaterialInstances/MI_Default_Opaque_DS.MI_Default_Opaque_DS",
}


def log(msg):
    unreal.log("[MJ R6] " + msg)


def cls_name(asset):
    return str(asset.asset_class_path.asset_name)


def pkg(asset):
    return str(asset.package_name)


def path_of(obj):
    return obj.get_path_name() if obj else ""


def blend_of(mat):
    try:
        return str(mat.get_editor_property("blend_mode"))
    except Exception:
        return "?"


def nanite_ok_blend(blend):
    b = (blend or "").upper()
    return ("OPAQUE" in b) or ("MASKED" in b)


def flags_of(mat):
    out = {"nanite": None, "ism": None}
    try:
        out["nanite"] = bool(mat.get_editor_property("used_with_nanite"))
    except Exception:
        pass
    try:
        out["ism"] = bool(mat.get_editor_property("used_with_instanced_static_meshes"))
    except Exception:
        pass
    return out


def walk_root(iface):
    """Return (root UMaterial or None, immediate parent path, chain of paths)."""
    chain = []
    cur = iface
    seen = set()
    immediate = None
    while cur is not None:
        p = path_of(cur)
        if p in seen:
            break
        seen.add(p)
        chain.append(p)
        parent = None
        try:
            parent = cur.get_editor_property("parent")
        except Exception:
            parent = None
        if parent is not None and immediate is None:
            immediate = path_of(parent)
        if isinstance(cur, unreal.Material):
            return cur, immediate, chain
        if parent is None:
            break
        cur = parent
    return cur if isinstance(cur, unreal.Material) else None, immediate, chain


def collect():
    assets = {}
    for folder in SCAN:
        try:
            found = reg.get_assets_by_path(folder, recursive=True)
        except Exception as exc:
            log("scan failed %s: %s" % (folder, exc))
            continue
        for a in found:
            assets[pkg(a)] = a
    return assets


def mesh_slots(mesh):
    slots = []
    try:
        mats = mesh.get_editor_property("static_materials")
    except Exception:
        mats = None
    if not mats:
        return slots
    for i, entry in enumerate(mats):
        try:
            iface = entry.get_editor_property("material_interface")
        except Exception:
            iface = None
        slots.append((i, path_of(iface) if iface else ""))
    return slots


def ensure_rodin():
    if not eal.does_asset_exist(RODIN):
        log("ERROR: M_RodinPBR missing (R1). Stop.")
        return None, None, None
    master = unreal.load_asset(RODIN)
    mi = unreal.load_asset(RODIN_MI) if eal.does_asset_exist(RODIN_MI) else None
    mi_ds = unreal.load_asset(RODIN_MI_DS) if eal.does_asset_exist(RODIN_MI_DS) else None
    return master, mi, mi_ds


def materials(apply=True):
    lines = []
    def add(s=""):
        lines.append(s)
        log(s)

    rodin, rodin_mi, rodin_mi_ds = ensure_rodin()
    if rodin is None:
        return False

    assets = collect()
    add("scanned %d assets in city/prop/shared folders" % len(assets))

    # Materials found directly, plus materials used by meshes in those folders.
    mat_paths = {}
    mesh_uses = []
    for path, a in sorted(assets.items()):
        kind = cls_name(a)
        if kind in MAT_CLASSES:
            mat_paths[path] = "folder"
        elif kind in MESH_CLASSES:
            mesh = unreal.load_asset(path)
            if not mesh:
                continue
            for idx, mpath in mesh_slots(mesh):
                if mpath:
                    mat_paths.setdefault(mpath.split(".")[0] if "." in mpath else mpath, "mesh")
                    mesh_uses.append((path, idx, mpath))

    add("materials to inspect: %d (mesh slots: %d)" % (len(mat_paths), len(mesh_uses)))

    changed_flags = []
    reparented = []
    skipped_blend = []
    already_ok = []
    missing = []
    engine_skip = []
    dirty_roots = {}

    def package_path(obj_path):
        return obj_path.split(".")[0] if "." in obj_path else obj_path

    for path in sorted(mat_paths):
        obj = unreal.load_asset(path)
        if not obj:
            missing.append(path)
            add("MISSING  %s" % path)
            continue
        root, immediate, chain = walk_root(obj)
        blend = blend_of(root) if root else blend_of(obj)
        fl = flags_of(root) if root else {"nanite": None, "ism": None}
        root_path = path_of(root) if root else ""
        add("MAT %s  parent=%s  root=%s  blend=%s  nanite=%s  ism=%s" % (
            path_of(obj), immediate or "-", root_path or "-", blend, fl["nanite"], fl["ism"]))

        if not apply:
            continue

        # Reparent instances still hanging off the engine glTF master.
        if immediate in GLTF_PARENTS:
            if path.startswith("/Engine") or path.startswith("/InterchangeAssets"):
                engine_skip.append(path)
                continue
            target = rodin_mi_ds if immediate and immediate.endswith("DS") else rodin_mi
            if target is None:
                target = rodin
            if isinstance(obj, unreal.MaterialInstanceConstant) or isinstance(obj, unreal.MaterialInstance):
                mel.set_material_instance_parent(obj, target)
                mel.update_material_instance(obj)
                eal.save_loaded_asset(obj)
                reparented.append("%s -> %s" % (path_of(obj), path_of(target)))
                add("REPARENT %s -> %s" % (path_of(obj), path_of(target)))
            continue

        if root is None:
            continue
        if root_path.startswith("/Engine") or root_path.startswith("/InterchangeAssets"):
            engine_skip.append(path)
            continue
        if not nanite_ok_blend(blend):
            skipped_blend.append("%s blend=%s" % (root_path, blend))
            add("SKIP BLEND %s (%s) — translucent/additive cannot be Nanite" % (root_path, blend))
            continue
        if fl["nanite"]:
            already_ok.append(root_path)
            continue
        root.set_editor_property("used_with_nanite", True)
        dirty_roots[root_path] = root
        changed_flags.append(root_path)
        add("FLAG Nanite on %s (was off, blend %s)" % (root_path, blend))

    for root_path, root in dirty_roots.items():
        mel.recompile_material(root)
        eal.save_loaded_asset(root)
        add("SAVED %s" % root_path)

    # Unique lists for the summary
    def uniq(seq):
        out = []
        seen = set()
        for x in seq:
            if x in seen:
                continue
            seen.add(x)
            out.append(x)
        return out

    changed_flags = uniq(changed_flags)
    reparented = uniq(reparented)
    skipped_blend = uniq(skipped_blend)
    already_ok = uniq(already_ok)

    add("")
    add("SUMMARY apply=%s" % apply)
    add("flagged Nanite (%d):" % len(changed_flags))
    for x in changed_flags:
        add("  " + x)
    add("reparented to Rodin (%d):" % len(reparented))
    for x in reparented:
        add("  " + x)
    add("skipped (blend not Nanite-ok) (%d):" % len(skipped_blend))
    for x in skipped_blend:
        add("  " + x)
    add("already had Nanite (%d unique roots)" % len(already_ok))
    add("engine/gltf left alone (%d)" % len(uniq(engine_skip)))
    add("missing (%d)" % len(missing))
    add("report -> %s" % REPORT)

    text = "\n".join(lines) + "\n"
    with open(REPORT, "w", encoding="utf-8") as f:
        f.write(text)
    return True


# Executed when run with: py "r6_unreal.py"
materials(apply=True)
