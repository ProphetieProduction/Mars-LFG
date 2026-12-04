# The truck's glass (brief 3.2, point 9). Run in the open editor (Output Log, Python):
#   py "<Project>\Outils\Truck\make_truck_glass.py"
# or with the editor closed: UnrealEditor-Cmd.exe <Project>\MegaJam2026.uproject -run=pythonscript -script=<that path>
# - /Game/Site/Shared/Textures/T_WindscreenDust : the dust map (make_windscreen.py), grey, linear
# - /Game/Site/Fx/M_TruckGlass : translucent, two-sided. AMJTruck puts it on SM_Truck's glass slot (windscreen and side
#   windows) as a dynamic instance and drives: Dust (0 clean .. 1 caked), CleanOld / CleanNew (dust left where the
#   wipers pass, before and after the stroke under way), Swept (0..1 of the stroke done), and the wipers' geometry
#   (PivotY, PivotS, Rin, Rout, SweepDeg). The windscreen is found on the mesh by its plane (Outils/Blender/assets_vehicles.py):
#   bottom edge at x 260, z 142 cm, raked back 56.3 degrees. No scratches: the old glass shimmered with them.
import os
import unreal

HERE = os.path.dirname(os.path.abspath(__file__))
tools = unreal.AssetToolsHelpers.get_asset_tools()
eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary

# ---- the dust map
task = unreal.AssetImportTask()
task.filename = os.path.join(HERE, "T_WindscreenDust.png")
task.destination_path = "/Game/Site/Shared/Textures"
task.automated = True
task.replace_existing = True
task.save = False
tools.import_asset_tasks([task])
tex = unreal.load_asset("/Game/Site/Shared/Textures/T_WindscreenDust")
tex.set_editor_property("srgb", False)
tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_GRAYSCALE)
tex.set_editor_property("lod_group", unreal.TextureGroup.TEXTUREGROUP_WORLD)
eal.save_loaded_asset(tex)

# ---- the material
PATH = "/Game/Site/Fx/M_TruckGlass"
if eal.does_asset_exist(PATH):
    # in an open editor the material may be loaded and in use: empty it and build it again in place
    mat = unreal.load_asset(PATH)
    mel.delete_all_material_expressions(mat)
else:
    mat = tools.create_asset("M_TruckGlass", "/Game/Site/Fx", unreal.Material, unreal.MaterialFactoryNew())
mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
mat.set_editor_property("two_sided", True)


def node(cls, x, y, **props):
    n = mel.create_material_expression(mat, cls, x, y)
    for key, value in props.items():
        n.set_editor_property(key, value)
    return n


def scalar(name, value, y):
    return node(unreal.MaterialExpressionScalarParameter, -1300, y, parameter_name=name, default_value=value)


# where this pixel is on the mesh, cm
world = node(unreal.MaterialExpressionWorldPosition, -1700, -300)
local = node(unreal.MaterialExpressionTransformPosition, -1500, -300,
             transform_source_type=unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD,
             transform_type=unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_LOCAL)
mel.connect_material_expressions(world, "", local, "")

# the dust map laid flat across the cab, about 1.1 m a tile
across = node(unreal.MaterialExpressionComponentMask, -1300, -450, r=False, g=True, b=True, a=False)
mel.connect_material_expressions(local, "", across, "")
scale = node(unreal.MaterialExpressionDivide, -1150, -450, const_b=110.0)
mel.connect_material_expressions(across, "", scale, "A")
grain = node(unreal.MaterialExpressionTextureSample, -1000, -450, texture=tex,
             sampler_type=unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_GRAYSCALE)
mel.connect_material_expressions(scale, "", grain, "UVs")

CODE = r"""
float3 d = P - float3(260.0, 0.0, 142.0);
float dn = dot(d, float3(0.8321, 0.0, 0.5547));
float s  = dot(d, float3(-0.5547, 0.0, 0.8321));
float ws = (dn > -1.5 && dn < 6.0 && s > -5.0) ? 1.0 : 0.0;
float amount = Dust * lerp(0.6, 1.0, ws);
if (ws > 0.5)
{
    // Two wipers, one each side, mirror images: in |y| each pivots at (PivotY, PivotS), parked flat toward the
    // edge (0 degrees) and swinging up to SweepDeg.
    float2 v = float2(abs(P.y) - PivotY, s - PivotS);
    float r = length(v);
    float th = degrees(atan2(v.y, v.x));
    float zone = smoothstep(Rin - 2.0, Rin + 2.0, r) * (1.0 - smoothstep(Rout - 2.0, Rout + 2.0, r))
               * smoothstep(-3.0, 0.0, v.y) * (1.0 - smoothstep(SweepDeg, SweepDeg + 3.0, th));
    float done = 1.0 - smoothstep(Swept * SweepDeg - 2.0, Swept * SweepDeg + 2.0, th);
    amount = lerp(amount, lerp(CleanOld, CleanNew, done), zone);
}
float a = saturate(amount * (0.3 + 0.95 * Grain));
return float4(0.07 + 0.6 * a, lerp(0.05, 0.85, a), saturate(1.3 * a), ws);
"""
custom = node(unreal.MaterialExpressionCustom, -700, -150, code=CODE,
              output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT4, description="TruckGlass")
names = ["P", "Grain", "Dust", "CleanOld", "CleanNew", "Swept", "PivotY", "PivotS", "Rin", "Rout", "SweepDeg"]
inputs = []
for n in names:
    ci = unreal.CustomInput()
    ci.set_editor_property("input_name", n)
    inputs.append(ci)
custom.set_editor_property("inputs", inputs)
mel.connect_material_expressions(local, "", custom, "P")
mel.connect_material_expressions(grain, "R", custom, "Grain")
defaults = {"Dust": 0.25, "CleanOld": 0.25, "CleanNew": 0.25, "Swept": 1.0,
            "PivotY": 14.0, "PivotS": 7.0, "Rin": 14.0, "Rout": 72.0, "SweepDeg": 95.0}
for i, (name, value) in enumerate(defaults.items()):
    mel.connect_material_expressions(scalar(name, value, -150 + i * 90), "", custom, name)


def channel(c, y):
    m = node(unreal.MaterialExpressionComponentMask, -400, y, r=c == "r", g=c == "g", b=c == "b", a=False)
    mel.connect_material_expressions(custom, "", m, "")
    return m


opacity, rough, mix = channel("r", -250), channel("g", -100), channel("b", 50)
clear = node(unreal.MaterialExpressionConstant3Vector, -400, 200, constant=unreal.LinearColor(0.55, 0.68, 0.72, 1.0))
dust = node(unreal.MaterialExpressionConstant3Vector, -400, 330, constant=unreal.LinearColor(0.62, 0.38, 0.23, 1.0))
colour = node(unreal.MaterialExpressionLinearInterpolate, -200, 200)
mel.connect_material_expressions(clear, "", colour, "A")
mel.connect_material_expressions(dust, "", colour, "B")
mel.connect_material_expressions(mix, "", colour, "Alpha")
mel.connect_material_property(colour, "", unreal.MaterialProperty.MP_BASE_COLOR)
mel.connect_material_property(opacity, "", unreal.MaterialProperty.MP_OPACITY)
mel.connect_material_property(rough, "", unreal.MaterialProperty.MP_ROUGHNESS)
mel.recompile_material(mat)
eal.save_loaded_asset(mat)
unreal.log("[MJ truck glass] written: %s, %s" % (tex.get_path_name(), mat.get_path_name()))
