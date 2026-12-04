# GarfTruck cab: dashboard top pad (M_Padding, light quilted texture, blown out by the sun) -> darker child, cab slot only.
import unreal
EAL = unreal.EditorAssetLibrary; MEL = unreal.MaterialEditingLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()
P = '/Game/Site/Shared/Materials/MI_Padding_Dark'
mi = EAL.load_asset(P) if EAL.does_asset_exist(P) else tools.create_asset('MI_Padding_Dark', '/Game/Site/Shared/Materials', unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
MEL.set_material_instance_parent(mi, EAL.load_asset('/Game/Site/Shared/Materials/M_Padding'))
MEL.set_material_instance_vector_parameter_value(mi, 'BaseColorFactor', unreal.LinearColor(0.045, 0.042, 0.04, 1.0))
MEL.set_material_instance_scalar_parameter_value(mi, 'RoughnessFactor', 0.9)
MEL.set_material_instance_scalar_parameter_value(mi, 'MetallicFactor', 0.1)
MEL.update_material_instance(mi)
EAL.save_asset(P, only_if_is_dirty=False)
cab = EAL.load_asset('/Game/Site/Meshes/SM_GarfTruck_Cab')
for i, s in enumerate(cab.get_editor_property('static_materials')):
    if str(s.material_slot_name) == 'M_Padding':
        cab.set_material(i, mi); unreal.log('[MJ pad] cab slot %d -> %s' % (i, P))
EAL.save_asset('/Game/Site/Meshes/SM_GarfTruck_Cab', only_if_is_dirty=False)
