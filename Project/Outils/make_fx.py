# Creates the effect materials of the game (engine flame, dust, placement outline, scorch decal). Run with the editor closed:
#   UnrealEditor-Cmd.exe <Project>\MegaJam2026.uproject -run=pythonscript -script=<Project>\Outils\make_fx.py
# - /Game/Site/Fx/M_Glow : unlit, additive, bright in the middle and fading at the silhouette (parameters Colour, Intensity)
# - /Game/Site/Fx/M_Dust : unlit, translucent soft puff (parameters Colour, Opacity)
# They are used on the engine's basic cone and sphere by AMJFx (Source/MegaJam2026/MJWorld.cpp).
import unreal

tools = unreal.AssetToolsHelpers.get_asset_tools()
eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary
FOLDER = "/Game/Site/Fx"


def node(mat, cls, x, y, **props):
    n = mel.create_material_expression(mat, cls, x, y)
    for key, value in props.items():
        n.set_editor_property(key, value)
    return n


def soft_edge(mat, power):
    """1 in the middle of the shape, 0 at its silhouette."""
    fresnel = node(mat, unreal.MaterialExpressionFresnel, -900, 300, exponent=1.0, base_reflect_fraction=0.0)
    inverse = node(mat, unreal.MaterialExpressionOneMinus, -700, 300)
    mel.connect_material_expressions(fresnel, "", inverse, "")
    sharp = node(mat, unreal.MaterialExpressionPower, -500, 300, const_exponent=power)
    mel.connect_material_expressions(inverse, "", sharp, "Base")
    return sharp


def make(name, blend):
    path = FOLDER + "/" + name
    if eal.does_asset_exist(path):
        eal.delete_asset(path)
    mat = tools.create_asset(name, FOLDER, unreal.Material, unreal.MaterialFactoryNew())
    mat.set_editor_property("blend_mode", blend)
    mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    return mat


glow = make("M_Glow", unreal.BlendMode.BLEND_ADDITIVE)
glow.set_editor_property("used_with_instanced_static_meshes", True)  # the night sky's stars are instances
colour = node(glow, unreal.MaterialExpressionVectorParameter, -900, 0, parameter_name="Colour", default_value=unreal.LinearColor(1.0, 0.55, 0.2, 1.0))
intensity = node(glow, unreal.MaterialExpressionScalarParameter, -900, 150, parameter_name="Intensity", default_value=8.0)
lit = node(glow, unreal.MaterialExpressionMultiply, -500, 50)
mel.connect_material_expressions(colour, "", lit, "A")
mel.connect_material_expressions(intensity, "", lit, "B")
out = node(glow, unreal.MaterialExpressionMultiply, -250, 150)
mel.connect_material_expressions(lit, "", out, "A")
mel.connect_material_expressions(soft_edge(glow, 2.5), "", out, "B")
mel.connect_material_property(out, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
mel.recompile_material(glow)
eal.save_loaded_asset(glow)

dust = make("M_Dust", unreal.BlendMode.BLEND_TRANSLUCENT)
colour = node(dust, unreal.MaterialExpressionVectorParameter, -900, 0, parameter_name="Colour", default_value=unreal.LinearColor(0.55, 0.30, 0.17, 1.0))
opacity = node(dust, unreal.MaterialExpressionScalarParameter, -900, 150, parameter_name="Opacity", default_value=0.5)
out = node(dust, unreal.MaterialExpressionMultiply, -250, 200)
mel.connect_material_expressions(opacity, "", out, "A")
mel.connect_material_expressions(soft_edge(dust, 3.0), "", out, "B")
mel.connect_material_property(colour, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
mel.connect_material_property(out, "", unreal.MaterialProperty.MP_OPACITY)
mel.recompile_material(dust)
eal.save_loaded_asset(dust)
unreal.log("[MJ fx] materials written: %s" % [str(a.asset_name) for a in unreal.AssetRegistryHelpers.get_asset_registry().get_assets_by_path(FOLDER)])

# /Game/Site/Fx/M_DustWall : the wall of dust before a storm. Same soft puff, but the fog is not applied on it
# (the haze would wash a wall a kilometre away into the colour of the sky). Parameters Colour, Opacity.
wall = make("M_DustWall", unreal.BlendMode.BLEND_TRANSLUCENT)
wall.set_editor_property("use_translucency_vertex_fog", False)
colour = node(wall, unreal.MaterialExpressionVectorParameter, -900, 0, parameter_name="Colour", default_value=unreal.LinearColor(0.4, 0.23, 0.12, 1.0))
opacity = node(wall, unreal.MaterialExpressionScalarParameter, -900, 150, parameter_name="Opacity", default_value=0.8)
out = node(wall, unreal.MaterialExpressionMultiply, -250, 200)
mel.connect_material_expressions(opacity, "", out, "A")
mel.connect_material_expressions(soft_edge(wall, 1.6), "", out, "B")
mel.connect_material_property(colour, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
mel.connect_material_property(out, "", unreal.MaterialProperty.MP_OPACITY)
mel.recompile_material(wall)
eal.save_loaded_asset(wall)

# /Game/Site/Fx/M_Ghost : the outline of something to build (gold) or to put down (pale blue).
# Unlit and see-through, brighter at the silhouette (parameters Colour, Opacity).
ghost = make("M_Ghost", unreal.BlendMode.BLEND_TRANSLUCENT)
ghost.set_editor_property("two_sided", True)
colour = node(ghost, unreal.MaterialExpressionVectorParameter, -900, 0, parameter_name="Colour", default_value=unreal.LinearColor(1.0, 0.74, 0.2, 1.0))
opacity = node(ghost, unreal.MaterialExpressionScalarParameter, -900, 150, parameter_name="Opacity", default_value=0.5)
fresnel = node(ghost, unreal.MaterialExpressionFresnel, -900, 300, exponent=1.6, base_reflect_fraction=0.5)
edge = node(ghost, unreal.MaterialExpressionMultiply, -500, 200)
mel.connect_material_expressions(opacity, "", edge, "A")
mel.connect_material_expressions(fresnel, "", edge, "B")
bright = node(ghost, unreal.MaterialExpressionMultiply, -500, 0, const_b=1.25)
mel.connect_material_expressions(colour, "", bright, "A")
mel.connect_material_property(bright, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
mel.connect_material_property(edge, "", unreal.MaterialProperty.MP_OPACITY)
mel.recompile_material(ghost)
eal.save_loaded_asset(ghost)
unreal.log("[MJ fx] ghost material written")

# /Game/Site/Fx/M_Scorch : the burnt patch the return ship's engines leave on the pad. A deferred decal,
# soot-dark in the middle and fading out towards its edge, a little uneven (parameter Opacity).
scorch = make("M_Scorch", unreal.BlendMode.BLEND_TRANSLUCENT)
scorch.set_editor_property("material_domain", unreal.MaterialDomain.MD_DEFERRED_DECAL)
scorch.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
uv = node(scorch, unreal.MaterialExpressionTextureCoordinate, -1300, 200)
centre = node(scorch, unreal.MaterialExpressionConstant2Vector, -1300, 350, r=0.5, g=0.5)
dist = node(scorch, unreal.MaterialExpressionDistance, -1100, 250)
mel.connect_material_expressions(uv, "", dist, "A")
mel.connect_material_expressions(centre, "", dist, "B")
twice = node(scorch, unreal.MaterialExpressionMultiply, -950, 250, const_b=2.0)
mel.connect_material_expressions(dist, "", twice, "A")
# uneven rim: the radius wobbles with the angle-free noise of the decal position
noise = node(scorch, unreal.MaterialExpressionNoise, -1100, 450, scale=0.012, levels=3, output_min=-0.15, output_max=0.15)
uneven = node(scorch, unreal.MaterialExpressionAdd, -800, 300)
mel.connect_material_expressions(twice, "", uneven, "A")
mel.connect_material_expressions(noise, "", uneven, "B")
inside = node(scorch, unreal.MaterialExpressionOneMinus, -650, 300)
mel.connect_material_expressions(uneven, "", inside, "")
core = node(scorch, unreal.MaterialExpressionMultiply, -560, 300, const_b=2.2)  # a solid dark core, then a soft rim
mel.connect_material_expressions(inside, "", core, "A")
clamp = node(scorch, unreal.MaterialExpressionSaturate, -450, 300)
mel.connect_material_expressions(core, "", clamp, "")
soft = node(scorch, unreal.MaterialExpressionPower, -350, 300, const_exponent=1.3)
mel.connect_material_expressions(clamp, "", soft, "Base")
opacity = node(scorch, unreal.MaterialExpressionScalarParameter, -350, 450, parameter_name="Opacity", default_value=0.0)
fade = node(scorch, unreal.MaterialExpressionMultiply, -150, 350)
mel.connect_material_expressions(soft, "", fade, "A")
mel.connect_material_expressions(opacity, "", fade, "B")
soot = node(scorch, unreal.MaterialExpressionConstant3Vector, -350, 0, constant=unreal.LinearColor(0.025, 0.018, 0.014, 1.0))
mel.connect_material_property(soot, "", unreal.MaterialProperty.MP_BASE_COLOR)
rough = node(scorch, unreal.MaterialExpressionConstant, -350, 120, r=0.95)
mel.connect_material_property(rough, "", unreal.MaterialProperty.MP_ROUGHNESS)
mel.connect_material_property(fade, "", unreal.MaterialProperty.MP_OPACITY)
mel.recompile_material(scorch)
eal.save_loaded_asset(scorch)
unreal.log("[MJ fx] scorch decal material written")
