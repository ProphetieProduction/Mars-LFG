import unreal
EAL = unreal.EditorAssetLibrary
p = '/Game/Site/Shared/Textures/T_Regolith_ORM'
t = EAL.load_asset(p)
t.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_DEFAULT)
t.set_editor_property('srgb', False)
EAL.save_asset(p, only_if_is_dirty=False)
files = t.get_editor_property('asset_import_data').extract_filenames()
unreal.log('[MJ import] ORM comp %s srgb %s files %s' % (t.get_editor_property('compression_settings'), t.get_editor_property('srgb'), files))
m = EAL.load_asset('/Game/Site/Ground/M_Ground')
unreal.log('[MJ import] M_Ground loaded %s' % bool(m))