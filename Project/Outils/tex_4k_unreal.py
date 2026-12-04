# Size cut, lot 2 (0.69 light package): every texture outside /Game/Art/City whose source is larger than 2048
# gets MaxTextureSize 2048. A 6144 source then cooks at 1536 (mips halve), so the GarfTruck (camera hero,
# 2048 minimum) is skipped and keeps its 3072. The engine mannequin's textures
# (/Game/Characters/Mannequins, never seen in game: the suit only borrows its animations) get 1024.
# Only that property changes. Safe to run again.
# Run with the editor CLOSED: UnrealEditor-Cmd.exe <uproject> -run=pythonscript -script="<this file>"
# Report in %TEMP%/tex_4k.txt with a cooked-size estimate (BC1 0.5 B/px, BC5/BC3/BC7 1 B/px, mips x 4/3).
import os
import unreal

eal = unreal.EditorAssetLibrary
reg = unreal.AssetRegistryHelpers.get_asset_registry()
TCS = unreal.TextureCompressionSettings
OUT = []


def capped(w, h, cap):
    while cap and (w > cap or h > cap):
        w, h = max(w // 2, 1), max(h // 2, 1)
    return w, h


def bpp(tex):
    cs = tex.get_editor_property("compression_settings")
    if cs in (TCS.TC_NORMALMAP, TCS.TC_BC7):
        return 1.0
    if cs == TCS.TC_DEFAULT and not tex.get_editor_property("compression_no_alpha"):
        return 0.75  # BC1 or BC3 depending on the source alpha: middle value
    return 0.5 if cs == TCS.TC_DEFAULT else 1.0


before = after = 0.0
n = 0
for a in reg.get_assets_by_path("/Game", recursive=True):
    if str(a.asset_class_path.asset_name) != "Texture2D":
        continue
    path = str(a.package_name)
    if path.startswith("/Game/Art/City/") or path.startswith("/Game/Site/Ground2K") or path.startswith("/Game/Site/GarfTruck/"):
        continue
    cap = 1024 if path.startswith("/Game/Characters/Mannequins/") else 2048
    tex = unreal.load_asset(path)
    if not tex:
        continue
    w, h = tex.blueprint_get_size_x(), tex.blueprint_get_size_y()
    old = tex.get_editor_property("max_texture_size")
    ow, oh = capped(w, h, old)
    nw, nh = capped(ow, oh, cap)
    if (nw, nh) == (ow, oh):
        continue
    b = bpp(tex) * 4.0 / 3.0
    before += ow * oh * b
    after += nw * nh * b
    tex.set_editor_property("max_texture_size", cap)
    eal.save_loaded_asset(tex, only_if_is_dirty=False)
    n += 1
    OUT.append("%s | source %dx%d | cap %d -> %d | cooked %dx%d -> %dx%d" % (path, w, h, old, cap, ow, oh, nw, nh))
OUT.append("textures %d, cooked estimate %.1f MB -> %.1f MB (gain %.1f MB, before Oodle)" % (n, before / 1e6, after / 1e6, (before - after) / 1e6))
unreal.log("[MJ tex4k] " + OUT[-1])
with open(os.path.join(os.environ.get("TEMP", "."), "tex_4k.txt"), "w") as fh:
    fh.write("\n".join(OUT) + "\n")
