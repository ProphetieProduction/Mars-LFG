# One shared library of materials and textures for the site meshes, instead of one copy per imported model.
# Run with the editor closed (import_assets.py also runs it after importing meshes):
#   UnrealEditor-Cmd.exe <Project>\MegaJam2026.uproject -run=pythonscript -script=<Project>\Outils\share_materials.py
# Every GLB carries its own copy of the same materials (M_Steel, M_PaintOrange...) and textures, and the import
# leaves them in /Game/Site/Import/<model>/. This moves one copy of each to /Game/Site/Shared/Materials and
# /Game/Site/Shared/Textures, points every mesh of /Game/Site/Meshes at it, then deletes /Game/Site/Import.
# - Two copies are the same when their textures have the same names and file sizes within 1 % (the packages are
#   never byte-identical: Unreal gives each its own GUID).
# - Same name, different pictures: both are kept, the less used one under another name (VARIANTS below).
# - MJ_DRY=1 only prints what would be done. Nothing is deleted while anything outside Import still points into it.
import os
import shutil
import unreal

IMPORT = "/Game/Site/Import"
MESHES = "/Game/Site/Meshes"
SHARED_M = "/Game/Site/Shared/Materials"
SHARED_T = "/Game/Site/Shared/Textures"
# The props carry a more scratched orange paint and crate plastic than the big models.
VARIANTS = {"PaintOrange": "PaintOrangeWorn", "CratePlastic": "CratePlasticWorn"}

CONTENT = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_content_dir())
registry = unreal.AssetRegistryHelpers.get_asset_registry()
eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary
HARD = unreal.AssetRegistryDependencyOptions(include_soft_package_references=False, include_hard_package_references=True,
                                             include_searchable_names=False, include_soft_management_references=False,
                                             include_hard_management_references=False)


def log(msg):
    unreal.log("[MJ share] " + msg)


def leaf(package):
    return package.rsplit("/", 1)[1]


def disk_size(package):
    path = os.path.join(CONTENT, package[len("/Game/"):].replace("/", os.sep) + ".uasset")
    return os.path.getsize(path) if os.path.isfile(path) else 0


def dependencies(package):
    return [str(d) for d in (registry.get_dependencies(package, HARD) or [])]


def referencers(package):
    return [str(r) for r in (registry.get_referencers(package, HARD) or [])]


def close(a, b):
    return abs(a - b) <= 0.01 * max(a, b, 1)


def texture_key(name):
    return name.rsplit("_", 1)[1]            # BC, N, ORM, BC1


def sampled(material):
    """Packages of the textures a material samples. Read on the loaded material: in the session that imported
    it, the asset registry does not know a new material's textures yet."""
    asset = unreal.load_asset(material)
    if not isinstance(asset, unreal.MaterialInterface):
        return []
    if isinstance(asset, unreal.MaterialInstanceConstant):      # what the glTF import makes
        textures = [value.parameter_value for value in asset.get_editor_property("texture_parameter_values")]
    else:
        textures = mel.get_used_textures(asset)
    return sorted({t.get_outermost().get_name() for t in textures if t})


def textures_of(material, folder, sizes):
    """{key: (package, size)} of the textures a material samples in a folder."""
    found = {}
    for dep in sampled(material):
        if dep.startswith(folder + "/") and leaf(dep).startswith("T_"):
            found[texture_key(leaf(dep))] = (dep, sizes.get(dep) or disk_size(dep))
    return found


def materials_outside():
    """The materials of the site that are not the meshes' own: the ground, the effects."""
    return [str(a.package_name) for a in registry.get_assets_by_path("/Game/Site", recursive=True)
            if not str(a.package_name).startswith((IMPORT + "/", SHARED_M + "/", SHARED_T + "/", MESHES + "/"))
            and isinstance(unreal.load_asset(str(a.package_name)), unreal.MaterialInterface)]


def same_textures(a, b):
    return set(a) == set(b) and all(close(a[k][1], b[k][1]) for k in a)


def share(dry=False):
    sizes = {}      # package -> file size, kept through the moves (a moved package is not on disk at once)
    moved = {}      # old package -> new package

    def move(source, target):
        if source in moved:
            return moved[source]
        sizes[target] = disk_size(source)
        if not dry:
            if not eal.rename_asset(source, target):
                raise RuntimeError("could not move %s to %s" % (source, target))
        moved[source] = target
        return target

    imported = [str(a.package_name) for a in registry.get_assets_by_path(IMPORT, recursive=True)]
    if not imported:
        log("nothing in " + IMPORT)
        return True
    meshes = sorted(str(a.package_name) for a in registry.get_assets_by_path(MESHES, recursive=False))

    # 1. What the meshes use: (mesh, slot, material package in Import, its textures).
    uses = []
    loaded = {}
    for package in meshes:
        mesh = unreal.load_asset(package)
        loaded[package] = mesh
        for index, slot in enumerate(mesh.static_materials):
            material = slot.material_interface
            path = material.get_outermost().get_name() if material else ""
            if path.startswith(IMPORT + "/"):
                uses.append((package, index, path, textures_of(path, IMPORT, sizes)))

    # 2. Group the copies of each material: the library first, then what the meshes bring.
    groups = {}     # material name (M_Steel) -> list of {name, textures, package, count}
    for data in registry.get_assets_by_path(SHARED_M, recursive=False):
        package = str(data.package_name)
        base = next((k for k, v in VARIANTS.items() if "M_" + v == leaf(package)), None)
        name = "M_" + base if base else leaf(package)
        groups.setdefault(name, []).append({"shared": package, "textures": textures_of(package, SHARED_T, sizes), "count": 0})
    for mesh, index, material, textures in uses:
        variants = groups.setdefault(leaf(material), [])
        group = next((g for g in variants if same_textures(g["textures"], textures)), None)
        if not group:
            group = {"shared": None, "source": material, "textures": textures, "count": 0}
            variants.append(group)
        group["count"] += 1

    # 3. Move one copy of each new group into the library; the most used keeps the plain name.
    for name in sorted(groups):
        stem = name[2:]
        taken = {leaf(g["shared"]) for g in groups[name] if g["shared"]}
        for group in sorted((g for g in groups[name] if not g["shared"]), key=lambda g: -g["count"]):
            choices = [stem, VARIANTS.get(stem, stem + "B")] + [stem + c for c in "CDEFGH"]
            new_stem = next(c for c in choices if "M_" + c not in taken)
            taken.add("M_" + new_stem)
            for key, (texture, _) in sorted(group["textures"].items()):
                move(texture, "%s/T_%s_%s" % (SHARED_T, new_stem, key))
            group["shared"] = move(group["source"], "%s/M_%s" % (SHARED_M, new_stem))
            log("%s: %s  (%d slots, from %s)" % (name, group["shared"], group["count"], group["source"]))
        if len(groups[name]) > 1:
            log("%s has %d different versions: %s" % (name, len(groups[name]), ", ".join(leaf(g["shared"]) for g in groups[name])))

    # 4. Textures that something else samples straight from Import (the ground material): moved as they are,
    # or, when the library already has that picture, the other user is pointed at the library copy.
    users = {}      # texture in Import -> the outside materials that sample it
    for material in materials_outside():
        for texture in sampled(material):
            if texture.startswith(IMPORT + "/"):
                users.setdefault(texture, []).append(material)
    for package, outside in sorted(users.items()):
        if package in moved:
            continue
        target = SHARED_T + "/" + leaf(package)
        if target not in sizes and not eal.does_asset_exist(target):
            log("%s -> %s (sampled by %s)" % (package, target, ", ".join(outside)))
            move(package, target)
        elif close(sizes.get(target) or disk_size(target), disk_size(package)):
            log("%s: %s now samples %s" % (leaf(package), ", ".join(outside), target))
            if not dry:
                for user in outside:
                    unreal.load_asset(user)
                eal.consolidate_assets(unreal.load_asset(target), [unreal.load_asset(package)])
        else:
            log("ERROR: %s is sampled by %s but %s is a different picture" % (package, outside, target))
            return False

    # 5. Point every mesh slot at the library.
    changed = set()
    for mesh, index, material, textures in uses:
        group = next(g for g in groups[leaf(material)] if same_textures(g["textures"], textures))
        if moved.get(material) == group["shared"]:
            changed.add(mesh)                 # the move itself re-pointed this slot
            continue
        if not dry:
            loaded[mesh].set_material(index, unreal.load_asset(group["shared"]))
        changed.add(mesh)
    log("%d slots on %d meshes -> %d materials, %d textures moved" % (
        len(uses), len(changed), sum(len(v) for v in groups.values()), sum(1 for t in moved.values() if t.startswith(SHARED_T))))
    if dry:
        return True
    for mesh in sorted(changed):
        eal.save_loaded_asset(loaded[mesh], only_if_is_dirty=False)
    eal.save_directory("/Game/Site", only_if_is_dirty=True, recursive=True)

    # 6. Import goes only when nothing outside it points into it any more.
    # Asked of the loaded meshes and materials first (the registry lags behind what this session saved).
    blockers = set()
    for package in meshes:
        for slot in loaded[package].static_materials:
            material = slot.material_interface
            path = material.get_outermost().get_name() if material else ""
            if path.startswith(IMPORT + "/"):
                blockers.add("%s <- %s" % (path, package))
    shared = [str(a.package_name) for a in registry.get_assets_by_path(SHARED_M, recursive=False)]
    for material in set(shared) | set(g["shared"] for v in groups.values() for g in v) | set(materials_outside()):
        for texture in sampled(material):
            if texture.startswith(IMPORT + "/"):
                blockers.add("%s <- %s" % (texture, material))
    saved_now = set(meshes) | set(materials_outside()) | set(moved)
    for data in registry.get_assets_by_path(IMPORT, recursive=True):
        for user in referencers(str(data.package_name)):
            if not user.startswith(IMPORT + "/") and user not in saved_now:
                blockers.add("%s <- %s" % (data.package_name, user))
    if blockers:
        for line in sorted(blockers):
            log("ERROR: still used: " + line)
        return False
    folder = os.path.join(CONTENT, "Site", "Import")
    eal.delete_directory(IMPORT)             # through the editor: it holds the files it has just imported
    shutil.rmtree(folder, ignore_errors=True)  # and whatever is left on disk (empty folders, old redirectors)
    if os.path.isdir(folder) and any(files for _, _, files in os.walk(folder)):
        log("ERROR: could not delete all of " + folder)
        return False
    log("deleted " + folder)
    return True


def check():
    """Every mesh slot and the ground: a material of the library, with all its textures on disk."""
    bad = 0
    packages = sorted(str(a.package_name) for a in registry.get_assets_by_path(MESHES, recursive=False))
    lines = []
    for package in packages:
        mesh = unreal.load_asset(package)
        names = []
        for index, slot in enumerate(mesh.static_materials):
            material = slot.material_interface
            path = material.get_outermost().get_name() if material else "NONE"
            names.append(leaf(path))
            if not path.startswith(SHARED_M + "/"):
                bad += 1
                log("ERROR: %s slot %d uses %s" % (package, index, path))
                continue
            for texture in sampled(path):
                if texture.startswith("/Game/") and not disk_size(texture):
                    bad += 1
                    log("ERROR: %s samples %s, which is not on disk" % (path, texture))
        lines.append("%s: %s" % (leaf(package), ", ".join(names)))
    for data in list(registry.get_assets_by_path("/Game/Site", recursive=True)) + list(registry.get_assets_by_path("/Game/Maps", recursive=True)):
        package = str(data.package_name)
        if package.startswith((IMPORT + "/", MESHES + "/")):
            continue                          # Import: just deleted; meshes: looked at above, slot by slot
        for dep in dependencies(package):
            if dep.startswith("/Game/") and not disk_size(dep) and not os.path.isfile(
                    os.path.join(CONTENT, dep[len("/Game/"):].replace("/", os.sep) + ".umap")):
                bad += 1
                log("ERROR: %s needs %s, which is not on disk" % (package, dep))
    for line in lines:
        log(line)
    log("check: %d meshes, %d problems" % (len(packages), bad))
    return bad == 0


if __name__ == "__main__":
    what = os.environ.get("MJ_WHAT", "share,check").split(",")
    dry = os.environ.get("MJ_DRY", "") == "1"
    ok = share(dry) if "share" in what else True
    if ok and "check" in what and not dry:
        check()
    log("done" if ok else "STOPPED")
