import unreal, os
def L(m): unreal.log("[MJ import] " + str(m))
EAL = unreal.EditorAssetLibrary
MEL = unreal.MaterialEditingLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()
# 1) Ground swap option 1: T_Regolith_* take the MarsDust 2K sources (M_Ground and RT_Tracks untouched).
for suf in ['BC', 'N', 'ORM']:
    src = EAL.load_asset('/Game/Site/Ground2K/T_Ground_MarsDust_' + suf)
    files = src.get_editor_property('asset_import_data').extract_filenames()
    f = files[0] if files and os.path.exists(files[0]) else None
    if not f:
        L('ground %s: source missing, skipped' % suf); continue
    keep = {k: src.get_editor_property(k) for k in ['compression_settings', 'srgb', 'lod_group']}
    t = unreal.AssetImportTask()
    t.filename = f
    t.destination_path = '/Game/Site/Shared/Textures'
    t.destination_name = 'T_Regolith_' + suf
    t.replace_existing = True
    t.automated = True
    t.save = False
    tools.import_asset_tasks([t])
    p = '/Game/Site/Shared/Textures/T_Regolith_' + suf
    dst = EAL.load_asset(p)
    for k, v in keep.items():
        dst.set_editor_property(k, v)
    EAL.save_asset(p, only_if_is_dirty=False)
    L('ground %s: reimported from %s, %dx%d, comp %s srgb %s' % (suf, os.path.basename(f), dst.blueprint_get_size_x(), dst.blueprint_get_size_y(), dst.get_editor_property('compression_settings'), dst.get_editor_property('srgb')))
# 2) Cabin ceiling: MI child of M_DarkMetal, metallic 0.2, roughness 0.6 (flat MR texture so the factors are the values).
parent = EAL.load_asset('/Game/Site/Shared/Materials/M_DarkMetal')
mi_path = '/Game/Site/Shared/Materials/MI_DarkMetal_Ceiling'
mi = EAL.load_asset(mi_path) if EAL.does_asset_exist(mi_path) else tools.create_asset('MI_DarkMetal_Ceiling', '/Game/Site/Shared/Materials', unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
MEL.set_material_instance_parent(mi, parent)
white = EAL.load_asset('/Engine/EngineResources/WhiteSquareTexture')
if white:
    MEL.set_material_instance_texture_parameter_value(mi, 'MetallicRoughnessTexture', white)
MEL.set_material_instance_scalar_parameter_value(mi, 'MetallicFactor', 0.2)
MEL.set_material_instance_scalar_parameter_value(mi, 'RoughnessFactor', 0.6)
MEL.update_material_instance(mi)
EAL.save_asset(mi_path, only_if_is_dirty=False)
L('ceiling MI: metallic %s roughness %s white MR %s' % (MEL.get_material_instance_scalar_parameter_value(mi, 'MetallicFactor'), MEL.get_material_instance_scalar_parameter_value(mi, 'RoughnessFactor'), bool(white)))
body_path = '/Game/Site/Meshes/SM_GarfTruck_Body'
body = EAL.load_asset(body_path)
slots = body.get_editor_property('static_materials')
idx = [i for i, s in enumerate(slots) if str(s.material_slot_name) == 'M_CabInterior']
if idx:
    body.set_material(idx[0], mi)
    EAL.save_asset(body_path, only_if_is_dirty=False)
    L('ceiling: SM_GarfTruck_Body slot %d M_CabInterior -> MI_DarkMetal_Ceiling' % idx[0])
else:
    L('ceiling: slot M_CabInterior not found, nothing assigned')
