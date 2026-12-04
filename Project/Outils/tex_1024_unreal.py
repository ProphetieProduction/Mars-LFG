# Size cut for the 0.69 package (> 1 GB): the R6 city textures and the cassette textures get MaxTextureSize 1024.
# Only that property changes; meshes, materials and other assets are untouched. Safe to run again.
# Run with the editor CLOSED: UnrealEditor-Cmd.exe <uproject> -run=pythonscript -script="<this file>"
# Report in %TEMP%/tex_1024.txt: each texture, its source size, the old and new cap, and a cooked-size estimate.
import os
import unreal

CAP = 1024
eal = unreal.EditorAssetLibrary
reg = unreal.AssetRegistryHelpers.get_asset_registry()
OUT = []


def cooked_bytes(w, h, normal, has_alpha):
    # BC1 = 0.5 byte per pixel, BC5 (normal) and BC3 (alpha) = 1 byte; full mip chain = x 4/3.
    bpp = 1.0 if (normal or has_alpha) else 0.5
    return w * h * bpp * 4.0 / 3.0


def capped(w, h, cap):
    while cap and (w > cap or h > cap):
        w, h = max(w // 2, 1), max(h // 2, 1)
    return w, h


before = after = 0.0
n = 0
for root in ("/Game/Art/City", "/Game/Site/Meshes/Cassette"):
    for a in reg.get_assets_by_path(root, recursive=True):
        if str(a.asset_class_path.asset_name) != "Texture2D":
            continue
        path = str(a.package_name)
        if root == "/Game/Art/City" and "/Textures/" not in path:
            continue
        tex = unreal.load_asset(path)
        w, h = tex.blueprint_get_size_x(), tex.blueprint_get_size_y()
        old = tex.get_editor_property("max_texture_size")
        normal = tex.get_editor_property("compression_settings") == unreal.TextureCompressionSettings.TC_NORMALMAP
        alpha = False  # Rodin base colour has no alpha: BC1
        ow, oh = capped(w, h, old if old else 0)
        nw, nh = capped(w, h, CAP)
        before += cooked_bytes(ow, oh, normal, alpha)
        after += cooked_bytes(nw, nh, normal, alpha)
        if old != CAP:
            tex.set_editor_property("max_texture_size", CAP)
            eal.save_loaded_asset(tex, only_if_is_dirty=False)
        n += 1
        OUT.append("%s | %dx%d | cap %d -> %d | cooked %dx%d -> %dx%d" % (path, w, h, old, CAP, ow, oh, nw, nh))
OUT.append("textures %d, cooked estimate %.1f MB -> %.1f MB (gain %.1f MB)" % (n, before / 1e6, after / 1e6, (before - after) / 1e6))
unreal.log("[MJ tex1024] " + OUT[-1])
with open(os.path.join(os.environ.get("TEMP", "."), "tex_1024.txt"), "w") as fh:
    fh.write("\n".join(OUT) + "\n")
