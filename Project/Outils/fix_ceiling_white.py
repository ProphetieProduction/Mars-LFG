# MI_DarkMetal_Ceiling had lost its parent M_DarkMetal (chain was MI_RodinPBR, BaseColor T_White): roof and pillars drew white.
import unreal
EAL = unreal.EditorAssetLibrary; MEL = unreal.MaterialEditingLibrary
mi = EAL.load_asset('/Game/Site/Shared/Materials/MI_DarkMetal_Ceiling')
dm = EAL.load_asset('/Game/Site/Shared/Materials/M_DarkMetal')
MEL.set_material_instance_parent(mi, dm)
for p, src in (('BaseColorTexture', 'BaseColorTexture'), ('NormalTexture', 'NormalTexture')):
    MEL.set_material_instance_texture_parameter_value(mi, p, MEL.get_material_instance_texture_parameter_value(dm, src))
MEL.set_material_instance_scalar_parameter_value(mi, 'MetallicFactor', 0.2)
MEL.set_material_instance_scalar_parameter_value(mi, 'RoughnessFactor', 0.6)
MEL.update_material_instance(mi)
EAL.save_asset('/Game/Site/Shared/Materials/MI_DarkMetal_Ceiling', only_if_is_dirty=False)
unreal.log('[MJ fix] parent %s bc %s' % (mi.get_editor_property('parent').get_name(), MEL.get_material_instance_texture_parameter_value(mi, 'BaseColorTexture').get_name()))
