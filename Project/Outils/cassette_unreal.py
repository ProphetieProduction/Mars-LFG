# R8b: the lost tape gets its own mesh (the art team's Rodin PBR cassette_garf_rodin_pbr.glb) instead of SM_SupplyCrate at 0.22.
# Imports into /Game/Site/Meshes/Cassette/SM_Cassette (Site.json: "mesh": "Cassette/SM_Cassette", scale 1).
# Size: longest side = SM_SupplyCrate longest side x 0.22, the size of the stand-in crate, so it reads the same
# on the ground. Material: the imported instance on MI_RodinPBR_DS with its 3 textures and the glTF static
# switches on (as the city buildings, R6). Nanite on. Nothing is deleted; the glb is only read.
# Run with the editor CLOSED: UnrealEditor-Cmd.exe <uproject> -run=pythonscript -script="<this file>"
# Safe to run again. Report in %TEMP%/cassette_import.txt.
import json
import os
import struct
import unreal

GLB = r"C:\MarsLFG\Docs\Art\Import\3.35\cassette\cassette_garf_rodin_pbr.glb"
DEST = "/Game/Site/Meshes/Cassette"
NAME = "SM_Cassette"
CRATE = "/Game/Site/Meshes/SM_SupplyCrate"
CRATE_SCALE = 0.22
TARGET = "/Game/Site/Shared/Materials/MI_RodinPBR_DS"
eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary
reg = unreal.AssetRegistryHelpers.get_asset_registry()
OUT = []


def log(msg):
    OUT.append(msg)
    unreal.log("[MJ cassette] " + msg)


def size(mesh):
    b = mesh.get_bounding_box()
    return (b.max.x - b.min.x, b.max.y - b.min.y, b.max.z - b.min.z)


def centre(mesh):
    b = mesh.get_bounding_box()
    return ((b.max.x + b.min.x) * 0.5, (b.max.y + b.min.y) * 0.5, b.min.z)


def glb_size(glb):
    # glTF is metres, Y up; Interchange maps glTF X, Z, Y onto Unreal X, Y, Z (measured on lot 1).
    with open(glb, "rb") as fh:
        head = fh.read(20)
        n = struct.unpack("<I", head[12:16])[0]
        j = json.loads(fh.read(n))
    lo, hi = [1e9] * 3, [-1e9] * 3
    for m in j["meshes"]:
        for p in m["primitives"]:
            a = j["accessors"][p["attributes"]["POSITION"]]
            lo = [min(lo[i], a["min"][i]) for i in range(3)]
            hi = [max(hi[i], a["max"][i]) for i in range(3)]
    d = [(hi[i] - lo[i]) * 100.0 for i in range(3)]
    return (d[0], d[2], d[1])


def scaled_options(k):
    # Same pipelines as a normal glTF import, only the uniform import scale changes (in memory, never saved).
    stack = unreal.InterchangePipelineStackOverride()
    used = []
    for path in ("/Interchange/Pipelines/DefaultGLTFAssetsPipeline", "/Interchange/Pipelines/DefaultGLTFPipeline"):
        p = unreal.load_asset(path)
        if p is None:
            continue
        if isinstance(p, unreal.InterchangeGenericAssetsPipeline):
            p.set_editor_property("import_offset_uniform_scale", k)
        stack.add_pipeline(p)
        used.append(path.rsplit("/", 1)[1])
    if not any(isinstance(unreal.load_asset(u if u.startswith("/") else "/Interchange/Pipelines/" + u), unreal.InterchangeGenericAssetsPipeline) for u in used):
        p = unreal.InterchangeGenericAssetsPipeline()
        p.set_editor_property("import_offset_uniform_scale", k)
        stack.add_pipeline(p)
        used.append("InterchangeGenericAssetsPipeline (new)")
    return stack, used


def model_mi(folder):
    for a in reg.get_assets_by_path(folder, recursive=True):
        if str(a.asset_class_path.asset_name) == "MaterialInstanceConstant" and str(a.asset_name).lower() == "model":
            return unreal.load_asset(str(a.package_name))
    return None


TEX_NAMES = (("baseColorTexture", "texture_diffuse", "BaseColorTexture"),
             ("normalTexture", "texture_normal", "NormalTexture"),
             ("metallicRoughnessTexture", "texture_metallic-texture_roughness", "MetallicRoughnessTexture"))


def glb_images(glb):
    # The 3 PBR images embedded in the glb, keyed like greenhouse_kit's textures.
    with open(glb, "rb") as fh:
        data = fh.read()
    n = struct.unpack("<I", data[12:16])[0]
    j = json.loads(data[20:20 + n])
    off = 20 + n
    blen = struct.unpack("<I", data[off:off + 4])[0]
    binc = data[off + 8:off + 8 + blen]
    m = j["materials"][0]
    refs = {"baseColorTexture": m.get("pbrMetallicRoughness", {}).get("baseColorTexture"),
            "metallicRoughnessTexture": m.get("pbrMetallicRoughness", {}).get("metallicRoughnessTexture"),
            "normalTexture": m.get("normalTexture")}
    out = {}
    for key, name, _ in TEX_NAMES:
        r = refs.get(key)
        if not r:
            continue
        img = j["images"][j["textures"][r["index"]]["source"]]
        bv = j["bufferViews"][img["bufferView"]]
        ext = ".png" if img.get("mimeType", "") == "image/png" else ".jpg"
        out[name] = (binc[bv.get("byteOffset", 0):bv.get("byteOffset", 0) + bv["byteLength"]], ext)
    return out


def any_mi(folder):
    for a in reg.get_assets_by_path(folder, recursive=True):
        if str(a.asset_class_path.asset_name) == "MaterialInstanceConstant":
            return unreal.load_asset(str(a.package_name))
    return None


def import_textures(glb, mi):
    folder = DEST + "/Textures"
    tmp = os.path.join(os.environ.get("TEMP", "."), "cassettetex")
    os.makedirs(tmp, exist_ok=True)
    imgs = glb_images(glb)
    done = []
    for key, name, param in TEX_NAMES:
        if name not in imgs:
            continue
        raw, ext = imgs[name]
        src = os.path.join(tmp, name + ext)
        with open(src, "wb") as fh:
            fh.write(raw)
        task = unreal.AssetImportTask()
        task.filename = src
        task.destination_path = folder
        task.destination_name = name
        task.replace_existing = True
        task.automated = True
        task.save = False
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        tex = unreal.load_asset(folder + "/" + name)
        if not tex:
            continue
        tex.set_editor_property("srgb", key == "baseColorTexture")
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP if key == "normalTexture" else unreal.TextureCompressionSettings.TC_DEFAULT)
        tex.set_editor_property("max_texture_size", 2048)
        eal.save_loaded_asset(tex, only_if_is_dirty=False)
        done.append((param, tex))
    if len(done) == 3:
        mel.clear_all_material_instance_parameters(mi)
        for param, tex in done:
            mel.set_material_instance_texture_parameter_value(mi, param, tex)
        for sw in ("bHasBaseColorTexture", "bHasMetallicRoughnessTexture", "bHasNormalTexture"):
            mel.set_material_instance_static_switch_parameter_value(mi, sw, True)
        mel.update_material_instance(mi)
    return [t.get_name() for _, t in done]


def run():
    crate = unreal.load_asset(CRATE)
    if not crate or not os.path.isfile(GLB):
        log("STOP, crate or glb missing"); return False
    want = max(size(crate)) * CRATE_SCALE
    g = glb_size(GLB)
    k = want / max(max(g), 0.001)
    task = unreal.AssetImportTask()
    task.filename = GLB
    task.destination_path = DEST
    task.destination_name = NAME
    task.replace_existing = True
    task.automated = True
    task.save = False
    task.options, used = scaled_options(k)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    paths = [str(p) for p in task.get_editor_property("imported_object_paths")]
    mesh = None
    for p in paths:
        o = unreal.load_asset(p)
        if isinstance(o, unreal.StaticMesh):
            mesh = o
    if not mesh:
        mesh = unreal.load_asset(DEST + "/" + NAME)
    log("imported: %s" % paths)
    if not mesh:
        log("STOP, mesh not imported"); return False
    s1 = size(mesh)
    if abs(max(s1) - want) > 0.02 * want:
        log("STOP, size %s, wanted longest %.1f cm, NOT saved" % (s1, want)); return False
    ns = mesh.get_editor_property("nanite_settings")
    ns.enabled = True
    mesh.set_editor_property("nanite_settings", ns)
    mi = None
    for p in paths:
        o = unreal.load_asset(p)
        if isinstance(o, unreal.MaterialInstanceConstant):
            mi = o
    mi = mi or model_mi(DEST) or any_mi(DEST)
    if not mi:
        log("STOP, no imported material instance, NOT saved"); return False
    mel.set_material_instance_parent(mi, unreal.load_asset(TARGET))
    mel.update_material_instance(mi)
    tex = import_textures(GLB, mi)
    if len(tex) != 3:
        log("STOP, %d of 3 textures, NOT saved" % len(tex)); return False
    n = len(mesh.static_materials)
    for i in range(n):
        mesh.set_material(i, mi)
    for obj in (mi, mesh):
        eal.save_loaded_asset(obj, only_if_is_dirty=False)
    names = []
    for a in reg.get_assets_by_path(DEST, recursive=True):
        eal.save_asset(str(a.package_name), only_if_is_dirty=False)
        names.append("%s (%s)" % (a.package_name, a.asset_class_path.asset_name))
    log("mesh asset %s" % mesh.get_path_name())
    log("OK, scale %.4f, size %.1f x %.1f x %.1f cm (crate x 0.22 longest %.1f), slots %d, material %s parent %s, textures %s, assets %s"
        % ((k,) + tuple(s1) + (want, n, mi.get_path_name(), TARGET, tex, names)))
    return True


run()
with open(os.path.join(os.environ.get("TEMP", "."), "cassette_import.txt"), "w") as fh:
    fh.write("\n".join(OUT) + "\n")


# Side check for R6 (read only): which /Game/Art/City meshes have a real /Game/ texture on their slot 0 instance
# with the glTF base-colour switch on. Same idea as -MJCityAudit, without opening the game.
def city_check():
    rows = []
    bare = 0
    for a in reg.get_assets_by_path("/Game/Art/City", recursive=True):
        if str(a.asset_class_path.asset_name) != "StaticMesh" or not str(a.asset_name).startswith("SM_City_"):
            continue
        m = unreal.load_asset(str(a.package_name))
        mat = m.get_material(0)
        texs = []
        sw = None
        if isinstance(mat, unreal.MaterialInstanceConstant):
            for tp in mat.get_editor_property("texture_parameter_values"):
                v = tp.get_editor_property("parameter_value")
                if v and v.get_path_name().startswith("/Game/"):
                    texs.append(v.get_name())
            sw = mel.get_material_instance_static_switch_parameter_value(mat, "bHasBaseColorTexture")
        ok = len(texs) > 0 and bool(sw)
        bare += 0 if ok else 1
        rows.append("%s | %s | tex %d | switch %s" % (a.asset_name, "TEXTURED" if ok else "NO TEXTURE", len(texs), sw))
    rows.append("total %d meshes, %d without texture" % (len(rows), bare))
    with open(os.path.join(os.environ.get("TEMP", "."), "city_check.txt"), "w") as fh:
        fh.write("\n".join(rows) + "\n")


city_check()
