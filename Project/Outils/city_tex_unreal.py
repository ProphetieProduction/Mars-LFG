# R6 lot 1, city textures (the art team's Rodin PBR .glb, same shape as the clay meshes).
# Reimports each glb onto the SAME asset /Game/Art/City/<f>/SM_City_<f> (same path, so CityMeshes.json and the
# placement do not move), like greenhouse_kit: SM_City_<f>/Materials/model + SM_City_<f>/Textures/texture_*.
# Then the imported 'model' instance is reparented from the engine glTF master onto MI_RodinPBR(_DS) (R1: the glTF
# master is not flagged for instanced / Nanite meshes, so it draws grey in game) and put on slot 0.
# Checks before saving: same shape (uniform factor on the 3 axes within 2 %), the glb is scaled by that factor
# (Interchange uniform import scale), then size within 2 % and the base centre within 2 % of the old mesh;
# Nanite keeps its old setting.
# Nothing is deleted. The .glb files are only read.
# Run ONLY where the meshes are not open elsewhere:
#   - in Prophete's open editor (Output Log, Python): py "<Project>/Outils/city_tex_unreal.py"
#   - or with the editor CLOSED: UnrealEditor-Cmd.exe <uproject> -run=pythonscript -script="<this file>"
# Safe to run again. Log lines start with [MJ R6 lot1]; report in %TEMP%/city_tex_lot1.txt.
import json
import os
import struct
import unreal

SRC = r"C:\MarsLFG\Docs\Art\Import\3.35\city_tex"
# Every <name>_rodin_pbr.glb the art team delivered (lot 1, lot 2...). A glb with no SM_City_<name> is skipped.
NAMES = sorted(n[:-len("_rodin_pbr.glb")] for n in os.listdir(SRC) if n.endswith("_rodin_pbr.glb"))
# MJ_CITYTEX_ONLY=a,b,c limits the pass to those names (a later lot, without redoing the earlier ones).
ONLY = [n for n in os.environ.get("MJ_CITYTEX_ONLY", "").split(",") if n]
if ONLY:
    NAMES = [n for n in NAMES if n in ONLY]
SHARED = "/Game/Site/Shared/Materials/"
GLTF_DS = "/InterchangeAssets/gltf/MaterialInstances/MI_Default_Opaque_DS.MI_Default_Opaque_DS"
GLTF = "/InterchangeAssets/gltf/MaterialInstances/MI_Default_Opaque.MI_Default_Opaque"
DRY = os.environ.get("MJ_CITYTEX_DRY", "") == "1"
eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary
reg = unreal.AssetRegistryHelpers.get_asset_registry()
OUT = []


def log(msg):
    OUT.append(msg)
    unreal.log("[MJ R6 lot1] " + msg)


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


def import_textures(f, glb, mi):
    folder = "/Game/Art/City/%s/SM_City_%s/Textures" % (f, f)
    tmp = os.path.join(os.environ.get("TEMP", "."), "citytex", f)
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
        # Same settings as greenhouse_kit: colour sRGB, normal map, linear metallic-roughness, 2048 max.
        tex.set_editor_property("srgb", key == "baseColorTexture")
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP if key == "normalTexture" else unreal.TextureCompressionSettings.TC_DEFAULT)
        tex.set_editor_property("max_texture_size", 2048)
        eal.save_loaded_asset(tex, only_if_is_dirty=False)
        done.append((param, tex))
    if len(done) == 3:
        mel.clear_all_material_instance_parameters(mi)
        for param, tex in done:
            mel.set_material_instance_texture_parameter_value(mi, param, tex)
        # The clay import left the glTF static switches off (no texture), so the shader ignored the textures
        # in game. Same switches as greenhouse_kit.
        for sw in ("bHasBaseColorTexture", "bHasMetallicRoughnessTexture", "bHasNormalTexture"):
            mel.set_material_instance_static_switch_parameter_value(mi, sw, True)
        mel.update_material_instance(mi)
    return [t.get_name() for _, t in done]


def one(f):
    glb = os.path.join(SRC, f + "_rodin_pbr.glb")
    path = "/Game/Art/City/%s/SM_City_%s" % (f, f)
    if not os.path.isfile(glb):
        log("%s: SKIP, no glb" % f); return False
    old = unreal.load_asset(path)
    if not old:
        log("%s: SKIP, no mesh at %s" % (f, path)); return False
    s0 = size(old)
    c0 = centre(old)
    nanite0 = old.get_editor_property("nanite_settings").enabled
    g = glb_size(glb)
    ks = [s0[i] / max(g[i], 0.001) for i in range(3)]
    k = sum(ks) / 3.0
    if max(ks) - min(ks) > 0.02 * k:
        log("%s: SKIP, not the same shape as the old mesh (factors %.3f %.3f %.3f)" % (f, ks[0], ks[1], ks[2])); return False
    if DRY:
        log("%s: dry run, size %.0f x %.0f x %.0f cm, nanite %s" % ((f,) + s0 + (nanite0,))); return True
    task = unreal.AssetImportTask()
    task.filename = glb
    task.destination_path = "/Game/Art/City/" + f
    task.destination_name = "SM_City_" + f
    task.replace_existing = True
    task.replace_existing_settings = False
    task.automated = True
    task.save = False
    task.options, used = scaled_options(k)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    mesh = unreal.load_asset(path)
    s1 = size(mesh)
    c1 = centre(mesh)
    bad = [i for i in range(3) if abs(s1[i] - s0[i]) > 0.02 * max(s0[i], 1.0)]
    off = [abs(c1[i] - c0[i]) for i in range(3)]
    how = "import scale via " + "+".join(used)
    if bad or max(off) > 0.02 * max(s0):
        log("%s: STOP, size %s -> %s or origin moved %s (factor %.3f, %s), NOT saved" % (f, s0, s1, off, k, how)); return False
    ns = mesh.get_editor_property("nanite_settings")
    if ns.enabled != nanite0:
        ns.enabled = nanite0
        mesh.set_editor_property("nanite_settings", ns)
    mi = model_mi("/Game/Art/City/%s/SM_City_%s" % (f, f)) or model_mi("/Game/Art/City/" + f)
    if not mi:
        log("%s: STOP, imported material 'model' not found, NOT saved" % f); return False
    parent = mi.get_editor_property("parent")
    pname = parent.get_path_name() if parent else ""
    # Same parent as greenhouse_kit (two-sided Rodin), never the engine glTF master (grey in game).
    target = SHARED + "MI_RodinPBR_DS"
    if pname != target + ".MI_RodinPBR_DS":
        mel.set_material_instance_parent(mi, unreal.load_asset(target))
        mel.update_material_instance(mi)
    tex = import_textures(f, glb, mi)
    if len(tex) != 3:
        log("%s: STOP, %d of 3 textures imported, NOT saved" % (f, len(tex))); return False
    mesh.set_material(0, mi)
    for obj in (mi, mesh):
        eal.save_loaded_asset(obj, only_if_is_dirty=False)
    for a in reg.get_assets_by_path("/Game/Art/City/" + f, recursive=True):
        if str(a.asset_class_path.asset_name) == "Texture2D":
            eal.save_asset(str(a.package_name), only_if_is_dirty=False)
    log("%s: OK, scale %.3f (%s), size %.0f x %.0f x %.0f cm (was %.0f x %.0f x %.0f), origin offset %.1f cm, nanite %s, material %s parent %s, textures %s"
        % ((f, k, how) + tuple(s1) + tuple(s0) + (max(off), nanite0, mi.get_path_name(), target, tex)))
    return True


def safe(f):
    # A glb that makes the import fail is skipped and noted; the others go on.
    try:
        return one(f)
    except Exception as e:
        log("%s: SKIP, import failed: %s" % (f, e))
        return False


ok = sum(1 for f in NAMES if safe(f))
log("done: %d / %d" % (ok, len(NAMES)))
with open(os.path.join(os.environ.get("TEMP", "."), "city_tex_lot1.txt"), "w") as fh:
    fh.write("\n".join(OUT) + "\n")
