# Builds the ground of the site: a Landscape in /Game/Maps/Site, from Heightmap.r16 (make_heightmap.py).
# Run with the editor closed:
#   UnrealEditor-Cmd.exe <Project>\MegaJam2026.uproject -run=pythonscript -script=<Project>\Outils\Terrain\make_landscape.py -AllowCommandletRendering
# - /Game/Site/Ground/M_Ground : the regolith of the old terrain mesh, laid by world position (6 m tile), with a
#   slow second scale and a darker tint on slopes so the ground does not repeat itself. It also reads the map of
#   tracks (below): ruts are darker with broken normals, their berms a little lighter, and really dug: the map
#   drives the material's Displacement, and Nanite tessellation (r.Nanite.AllowTessellation / r.Nanite.Tessellation
#   in DefaultEngine.ini) cuts the ground fine enough near the camera to carve them in relief.
# - /Game/Site/Ground/RT_Tracks : the loose sand, a render target the game draws wheel ruts and boot prints into
#   (AMJGameMode / UMJTracks, MJTracks.cpp). 2048 x 2048 over 102.4 m (5 cm a texel), wrapped over the world, so it
#   always holds the ground around the camera. Red: sand height / 20 cm (UMJTracks, a grid on the CPU): 0.5 untouched (10 cm), 0 the hard ground.
# - /Game/Site/Ground/M_TrackStamp : what the game draws with. A strip (U = how deep, V across the rut: dug in the
#   middle, a berm on each side) or, with Round = 1, a round print of the depth Depth.
# Only the material and the track assets, without touching the map: set MJ_GROUND=material.
# The material and Nanite turned on for the landscape already in the map, heights untouched: set MJ_GROUND=nanite.
# - The Landscape: 16 x 16 components of 63 quads, 1009 vertices a side, 2 km square centred on the site, rendered
#   with Nanite (built when the map is saved). Replaces any landscape already in the map. The game finds it at
#   start (AMJGameMode::Ground). Collision stays the landscape's own: the displaced ruts are only seen.
import os
import unreal

HERE = os.path.dirname(os.path.abspath(__file__))
HEIGHTMAP = os.path.join(HERE, "Heightmap.r16")
MAP = "/Game/Maps/Site"
FOLDER = "/Game/Site/Ground"
TEX = "/Game/Site/Shared/Textures/"
QUAD = 200000.0 / 1008.0      # cm per quad: 2 km over 1008 quads
SCALE_Z = 100.0               # must match make_heightmap.py

eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()


def log(msg):
    unreal.log("[MJ landscape] " + msg)


def node(mat, cls, x, y, **props):
    n = mel.create_material_expression(mat, cls, x, y)
    for key, value in props.items():
        n.set_editor_property(key, value)
    return n


def sampler(mat, texture, uv, x, y, kind):
    s = node(mat, unreal.MaterialExpressionTextureSample, x, y)
    s.set_editor_property("texture", unreal.load_asset(TEX + texture))
    s.set_editor_property("sampler_type", kind)
    mel.connect_material_expressions(uv, "", s, "UVs")
    return s


TRACK_SIZE = 2048            # texels a side; must match MJTracks.cpp
TRACK_SPAN = 10240.0         # cm a side: 5 cm a texel
TRACK_DEPTH = 10.0           # cm: the sand layer. Red = sand height / 20 cm: 0.5 untouched, 0 the hard ground, 1 a 10 cm heap


def link(a, b, pin="", out=""):
    mel.connect_material_expressions(a, out, b, pin)
    return b


def make_tracks():
    """The render target of the loose sand, and the material the game stamps it with."""
    path = FOLDER + "/RT_Tracks"
    rt = unreal.load_asset(path) if eal.does_asset_exist(path) else tools.create_asset(
        "RT_Tracks", FOLDER, unreal.TextureRenderTarget2D, unreal.TextureRenderTargetFactoryNew())
    rt.set_editor_property("render_target_format", unreal.TextureRenderTargetFormat.RTF_RGBA16F)
    rt.set_editor_property("size_x", TRACK_SIZE)
    rt.set_editor_property("size_y", TRACK_SIZE)
    rt.set_editor_property("address_x", unreal.TextureAddress.TA_WRAP)
    rt.set_editor_property("address_y", unreal.TextureAddress.TA_WRAP)
    rt.set_editor_property("clear_color", unreal.LinearColor(0.5, 0.5, 0.5, 1.0))
    rt.set_editor_property("auto_generate_mips", False)
    eal.save_loaded_asset(rt)

    path = FOLDER + "/M_TrackStamp"
    if eal.does_asset_exist(path):
        mat = unreal.load_asset(path)
        mel.delete_all_material_expressions(mat)
    else:
        mat = tools.create_asset("M_TrackStamp", FOLDER, unreal.Material, unreal.MaterialFactoryNew())
    mat.set_editor_property("material_domain", unreal.MaterialDomain.MD_UI)
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    uv = node(mat, unreal.MaterialExpressionTextureCoordinate, -1800, 0)
    u = link(uv, node(mat, unreal.MaterialExpressionComponentMask, -1600, -100, r=True, g=False, b=False, a=False))
    v = link(uv, node(mat, unreal.MaterialExpressionComponentMask, -1600, 100, r=False, g=True, b=False, a=False))
    is_round = node(mat, unreal.MaterialExpressionScalarParameter, -1600, 400, parameter_name="Round", default_value=0.0)
    depth_p = node(mat, unreal.MaterialExpressionScalarParameter, -1600, 550, parameter_name="Depth", default_value=0.9)
    # Distance from the middle, 0..1: across a strip, or from the centre of a round print.
    v_c = link(v, node(mat, unreal.MaterialExpressionSubtract, -1400, 100, const_b=0.5), "A")
    c_strip = link(link(v_c, node(mat, unreal.MaterialExpressionAbs, -1250, 100)), node(mat, unreal.MaterialExpressionMultiply, -1100, 100, const_b=2.0), "A")
    uv_c = link(uv, node(mat, unreal.MaterialExpressionSubtract, -1400, 250, const_b=0.5), "A")
    c_round = link(link(uv_c, node(mat, unreal.MaterialExpressionLength, -1250, 250)), node(mat, unreal.MaterialExpressionMultiply, -1100, 250, const_b=2.0), "A")
    c = node(mat, unreal.MaterialExpressionLinearInterpolate, -900, 150)
    link(c_strip, c, "A"); link(c_round, c, "B"); link(is_round, c, "Alpha")
    d = node(mat, unreal.MaterialExpressionLinearInterpolate, -900, 450)
    link(u, d, "A"); link(depth_p, d, "B"); link(is_round, d, "Alpha")

    def hump(centre, half, y):
        """1 at centre, 0 at centre +- half, a parabola between."""
        off = link(c, node(mat, unreal.MaterialExpressionSubtract, -700, y, const_b=centre), "A")
        rel = link(off, node(mat, unreal.MaterialExpressionDivide, -550, y, const_b=half), "A")
        sq = node(mat, unreal.MaterialExpressionMultiply, -400, y)
        link(rel, sq, "A"); link(rel, sq, "B")
        return link(link(sq, node(mat, unreal.MaterialExpressionOneMinus, -250, y)), node(mat, unreal.MaterialExpressionSaturate, -100, y))

    dug = hump(0.0, 0.62, 0)
    berm = hump(0.8, 0.2, 200)
    shape = node(mat, unreal.MaterialExpressionSubtract, 100, 100)          # berm * 0.6 - dug
    link(link(berm, node(mat, unreal.MaterialExpressionMultiply, 0, 200, const_b=0.6), "A"), shape, "A")
    link(dug, shape, "B")
    scaled = node(mat, unreal.MaterialExpressionMultiply, 250, 100)
    link(shape, scaled, "A"); link(d, scaled, "B")
    half = link(scaled, node(mat, unreal.MaterialExpressionMultiply, 400, 100, const_b=0.5), "A")
    value = link(half, node(mat, unreal.MaterialExpressionAdd, 550, 100, const_b=0.5), "A")
    mel.connect_material_property(value, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    # Opaque over the rut and its berms, fading out at the very edge; a shallow pass changes less than a deep one.
    edge = link(link(link(c, node(mat, unreal.MaterialExpressionOneMinus, -700, 600)), node(mat, unreal.MaterialExpressionMultiply, -550, 600, const_b=8.0), "A"),
                node(mat, unreal.MaterialExpressionSaturate, -400, 600))
    weight = link(link(d, node(mat, unreal.MaterialExpressionMultiply, -550, 750, const_b=0.5), "A"), node(mat, unreal.MaterialExpressionAdd, -400, 750, const_b=0.5), "A")
    alpha = node(mat, unreal.MaterialExpressionMultiply, -200, 650)
    link(edge, alpha, "A"); link(link(weight, node(mat, unreal.MaterialExpressionSaturate, -300, 750)), alpha, "B")
    mel.connect_material_property(alpha, "", unreal.MaterialProperty.MP_OPACITY)
    mel.recompile_material(mat)
    eal.save_loaded_asset(mat)
    log("tracks written: RT_Tracks, M_TrackStamp")
    return rt


def make_material(tracks):
    path = FOLDER + "/M_Ground"
    if eal.does_asset_exist(path):
        # Kept in place, so the Landscape in the map goes on pointing at it.
        mat = unreal.load_asset(path)
        mel.delete_all_material_expressions(mat)
    else:
        mat = tools.create_asset("M_Ground", FOLDER, unreal.Material, unreal.MaterialFactoryNew())
    mat.set_editor_property("tangent_space_normal", False)   # the normal is given in world space (the ruts are)

    world = node(mat, unreal.MaterialExpressionWorldPosition, -1600, 0)
    xy = node(mat, unreal.MaterialExpressionComponentMask, -1400, 0, r=True, g=True, b=False, a=False)
    mel.connect_material_expressions(world, "", xy, "")
    uv = node(mat, unreal.MaterialExpressionDivide, -1200, 0, const_b=600.0)         # 6 m tile
    mel.connect_material_expressions(xy, "", uv, "A")
    uv_far = node(mat, unreal.MaterialExpressionDivide, -1200, 300, const_b=4300.0)  # slow second scale
    mel.connect_material_expressions(xy, "", uv_far, "A")

    colour = sampler(mat, "T_Regolith_BC", uv, -900, -200, unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    colour_far = sampler(mat, "T_Regolith_BC", uv_far, -900, 300, unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    normal = sampler(mat, "T_Regolith_N", uv, -900, 700, unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    orm = sampler(mat, "T_Regolith_ORM", uv, -900, 1100, unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)

    # Base colour: near detail, made lighter or darker (never more saturated) by the brightness of the slow
    # scale, about 1 on average (0.12 = mean luminance of T_Regolith_BC); darker on slopes.
    weights = node(mat, unreal.MaterialExpressionConstant3Vector, -800, 450, constant=unreal.LinearColor(0.2126, 0.7152, 0.0722, 1.0))
    far_lum = node(mat, unreal.MaterialExpressionDotProduct, -650, 300)
    mel.connect_material_expressions(colour_far, "RGB", far_lum, "A")
    mel.connect_material_expressions(weights, "", far_lum, "B")
    far_half = node(mat, unreal.MaterialExpressionMultiply, -550, 300, const_b=0.5 / 0.12)
    mel.connect_material_expressions(far_lum, "", far_half, "A")
    far_gain = node(mat, unreal.MaterialExpressionAdd, -450, 300, const_b=0.5)
    mel.connect_material_expressions(far_half, "", far_gain, "A")
    mixed = node(mat, unreal.MaterialExpressionMultiply, -400, 0)
    mel.connect_material_expressions(colour, "RGB", mixed, "A")
    mel.connect_material_expressions(far_gain, "", mixed, "B")
    vnormal = node(mat, unreal.MaterialExpressionVertexNormalWS, -900, -500)
    up = node(mat, unreal.MaterialExpressionComponentMask, -700, -500, r=False, g=False, b=True, a=False)
    mel.connect_material_expressions(vnormal, "", up, "")
    steep = node(mat, unreal.MaterialExpressionOneMinus, -550, -500)
    mel.connect_material_expressions(up, "", steep, "")
    steep_k = node(mat, unreal.MaterialExpressionMultiply, -400, -500, const_b=3.0)
    mel.connect_material_expressions(steep, "", steep_k, "A")
    steep_c = node(mat, unreal.MaterialExpressionSaturate, -250, -500)
    mel.connect_material_expressions(steep_k, "", steep_c, "")
    rocky = node(mat, unreal.MaterialExpressionMultiply, -250, -300)
    mel.connect_material_expressions(mixed, "", rocky, "A")
    tint = node(mat, unreal.MaterialExpressionConstant3Vector, -400, -300, constant=unreal.LinearColor(0.7, 0.66, 0.64, 1.0))
    mel.connect_material_expressions(tint, "", rocky, "B")
    base = node(mat, unreal.MaterialExpressionLinearInterpolate, -100, -100)
    mel.connect_material_expressions(mixed, "", base, "A")
    mel.connect_material_expressions(rocky, "", base, "B")
    mel.connect_material_expressions(steep_c, "", base, "Alpha")

    # The loose sand: the map of tracks around the camera (it repeats every 102.4 m, so it fades out before that).
    tuv = link(xy, node(mat, unreal.MaterialExpressionDivide, -1200, 1500, const_b=TRACK_SPAN), "A")
    texel = 1.0 / TRACK_SIZE

    def height(offset, y):
        at = tuv
        if offset:
            shift = node(mat, unreal.MaterialExpressionConstant2Vector, -1100, y + 100, r=offset[0], g=offset[1])
            at = node(mat, unreal.MaterialExpressionAdd, -950, y)
            link(tuv, at, "A"); link(shift, at, "B")
        s = node(mat, unreal.MaterialExpressionTextureSample, -800, y)
        s.set_editor_property("texture", tracks)
        s.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        link(at, s, "UVs")
        centred = node(mat, unreal.MaterialExpressionSubtract, -550, y, const_b=0.5)
        link(s, centred, "A", "R")
        return link(centred, node(mat, unreal.MaterialExpressionMultiply, -400, y, const_b=2.0), "A")   # -1 dug 5 cm .. +1

    h0 = height(None, 1500)
    hx = height((texel, 0.0), 1750)
    hy = height((0.0, texel), 2000)
    camera = link(node(mat, unreal.MaterialExpressionCameraPositionWS, -1400, 2300),
                  node(mat, unreal.MaterialExpressionComponentMask, -1200, 2300, r=True, g=True, b=False, a=False))
    away = node(mat, unreal.MaterialExpressionDistance, -1000, 2300)
    link(xy, away, "A"); link(camera, away, "B")
    near = link(link(link(away, node(mat, unreal.MaterialExpressionSubtract, -850, 2300, const_b=4300.0), "A"),
                     node(mat, unreal.MaterialExpressionDivide, -700, 2300, const_b=-700.0), "A"),
                node(mat, unreal.MaterialExpressionSaturate, -550, 2300))                                # 1 near, 0 from 43 m

    def faded(a, y):
        m = node(mat, unreal.MaterialExpressionMultiply, -200, y)
        link(a, m, "A"); link(near, m, "B")
        return m

    dug = faded(link(link(h0, node(mat, unreal.MaterialExpressionMultiply, -350, 1450, const_b=-1.0), "A"), node(mat, unreal.MaterialExpressionSaturate, -280, 1450)), 1450)
    berm = faded(link(h0, node(mat, unreal.MaterialExpressionSaturate, -280, 1600)), 1600)
    # Colour: sand turned over is darker, the berm catches a little more light.
    shade = node(mat, unreal.MaterialExpressionAdd, 100, 1500)
    link(link(link(dug, node(mat, unreal.MaterialExpressionMultiply, -50, 1450, const_b=-0.4), "A"), node(mat, unreal.MaterialExpressionAdd, 30, 1450, const_b=1.0), "A"), shade, "A")
    link(link(berm, node(mat, unreal.MaterialExpressionMultiply, -50, 1600, const_b=0.16), "A"), shade, "B")
    tracked = node(mat, unreal.MaterialExpressionMultiply, 250, -100)
    link(base, tracked, "A"); link(shade, tracked, "B")
    mel.connect_material_property(tracked, "", unreal.MaterialProperty.MP_BASE_COLOR)

    # Normal, in world space: the regolith's own, tipped by the slope of the tracks (one texel = 5 cm, full depth = 5 cm;
    # a little steeper than true so the ruts read in a low sun).
    def slope(h, y):
        diff = node(mat, unreal.MaterialExpressionSubtract, -200, y)
        link(h0, diff, "A"); link(h, diff, "B")                     # -(dh): the normal leans away from the rise
        return faded(link(diff, node(mat, unreal.MaterialExpressionMultiply, -100, y, const_b=2.6), "A"), y)

    lean_xy = node(mat, unreal.MaterialExpressionAppendVector, 100, 1900)
    link(slope(hx, 1800), lean_xy, "A"); link(slope(hy, 2000), lean_xy, "B")
    lean = node(mat, unreal.MaterialExpressionAppendVector, 250, 1900)
    link(lean_xy, lean, "A"); link(node(mat, unreal.MaterialExpressionConstant, 100, 2100, r=0.0), lean, "B")
    world_n = node(mat, unreal.MaterialExpressionTransform, -500, 700,
                   transform_source_type=unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT,
                   transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    link(normal, world_n, "", "RGB")
    tipped = node(mat, unreal.MaterialExpressionAdd, 400, 800)
    link(world_n, tipped, "A"); link(lean, tipped, "B")
    final_n = link(tipped, node(mat, unreal.MaterialExpressionNormalize, 550, 800), "VectorInput")
    mel.connect_material_property(final_n, "", unreal.MaterialProperty.MP_NORMAL)

    occlusion = node(mat, unreal.MaterialExpressionMultiply, 250, 1100)
    link(orm, occlusion, "A", "R")
    link(link(link(dug, node(mat, unreal.MaterialExpressionMultiply, -50, 1250, const_b=-0.5), "A"), node(mat, unreal.MaterialExpressionAdd, 30, 1250, const_b=1.0), "A"), occlusion, "B")
    mel.connect_material_property(occlusion, "", unreal.MaterialProperty.MP_AMBIENT_OCCLUSION)
    mel.connect_material_property(orm, "G", unreal.MaterialProperty.MP_ROUGHNESS)
    mel.connect_material_property(orm, "B", unreal.MaterialProperty.MP_METALLIC)

    # Relief: the same height, faded with distance like the rest, carved into the ground by Nanite tessellation.
    # Displacement = (value - 0.5) x magnitude along the normal: value 0 is a full-depth rut, TRACK_DEPTH down.
    relief = link(link(faded(h0, 2500), node(mat, unreal.MaterialExpressionMultiply, 0, 2500, const_b=0.5), "A"),
                  node(mat, unreal.MaterialExpressionAdd, 150, 2500, const_b=0.5), "A")
    mel.connect_material_property(relief, "", unreal.MaterialProperty.MP_DISPLACEMENT)
    mat.set_editor_property("enable_tessellation", True)
    scaling = unreal.DisplacementScaling()
    # Nanite displaces the landscape in its own space, before its scale: its Z scale (SCALE_Z) would multiply it.
    scaling.set_editor_property("magnitude", 2.0 * TRACK_DEPTH / SCALE_Z)
    scaling.set_editor_property("center", 0.5)
    mat.set_editor_property("displacement_scaling", scaling)
    mel.set_material_usage(mat, unreal.MaterialUsage.MATUSAGE_NANITE)
    mel.recompile_material(mat)
    eal.save_loaded_asset(mat)
    log("material written: " + path)
    return mat


def make_landscape(material):
    if not unreal.EditorLoadingAndSavingUtils.load_map(MAP):
        raise RuntimeError("could not open " + MAP)
    land = unreal.get_editor_subsystem(unreal.LandscapeEditorSubsystem)
    for old in land.get_landscapes():
        log("removing the old landscape " + old.get_name())
        land.delete_landscape(old)
    landscape = land.create_landscape(unreal.Vector(0.0, 0.0, 0.0), unreal.Rotator(0.0, 0.0, 0.0),
                                      unreal.Vector(QUAD, QUAD, SCALE_Z), unreal.IntPoint(16, 16), 1, 63, material)
    landscape.set_actor_label("Ground")
    landscape.set_editor_property("enable_nanite", True)    # the Nanite mesh is built when the map is saved
    land.import_heightmap_from_file(landscape, "Layer", HEIGHTMAP)
    heights = land.get_heightmap_data(landscape, "")          # runs the pending merge before saving
    res = land.get_landscape_resolution(landscape)
    centre = heights[(res.y // 2) * res.x + res.x // 2]
    log("landscape %d x %d, centre z %.1f cm, min %.0f, max %.0f cm" % (res.x, res.y, centre, min(heights), max(heights)))
    unreal.get_editor_subsystem(unreal.LevelEditorSubsystem).save_current_level()
    log("map saved")


def nanite_in_place():
    """Nanite on for the landscape already in the map, heights untouched; saving the map builds its Nanite mesh."""
    if not unreal.EditorLoadingAndSavingUtils.load_map(MAP):
        raise RuntimeError("could not open " + MAP)
    found = unreal.get_editor_subsystem(unreal.LandscapeEditorSubsystem).get_landscapes()
    if not found:
        raise RuntimeError("no landscape in " + MAP + ": run without MJ_GROUND to build it")
    for landscape in found:
        landscape.set_editor_property("enable_nanite", True)
        log("Nanite on for " + landscape.get_name())
    unreal.get_editor_subsystem(unreal.LevelEditorSubsystem).save_current_level()
    log("map saved")


mode = os.environ.get("MJ_GROUND", "")
if mode == "material":
    make_material(make_tracks())
elif mode == "nanite":
    make_material(make_tracks())
    nanite_in_place()
else:
    make_landscape(make_material(make_tracks()))
log("done")
