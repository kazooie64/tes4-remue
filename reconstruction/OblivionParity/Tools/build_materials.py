"""Run inside UnrealEditor-Cmd. Import verified source textures listed in the optional import plan."""
import hashlib
import json
from pathlib import Path
import unreal

root = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir()))
folder = '/Game/ParityMaterials'
name = 'M_ArchiveDiffuse'
asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
material = unreal.load_asset(f'{folder}/{name}')
if material is None:
    material = asset_tools.create_asset(name, folder, unreal.Material, unreal.MaterialFactoryNew())
    if material is None:
        raise RuntimeError('Could not create archive material')
    edit = unreal.MaterialEditingLibrary
    sample = edit.create_material_expression(material, unreal.MaterialExpressionTextureSampleParameter2D, -320, 0)
    sample.set_editor_property('parameter_name', 'DiffuseMap')
    sample.set_editor_property('texture', unreal.load_asset('/Engine/EngineResources/DefaultTexture'))
    if not edit.connect_material_property(sample, 'RGB', unreal.MaterialProperty.MP_BASE_COLOR):
        raise RuntimeError('Diffuse RGB connection failed')
    edit.recompile_material(material)
    if not unreal.EditorAssetLibrary.save_loaded_asset(material):
        raise RuntimeError('Material save failed')

plan = root / 'Tools/atlas-textures.json'
imported = []
if plan.exists():
    for source in json.loads(plan.read_bytes())['textures']:
        path = Path(source['png'])
        if hashlib.sha256(path.read_bytes()).hexdigest() != source['png_sha256']:
            raise ValueError(f'Converted texture digest mismatch: {path}')
        task=unreal.AssetImportTask()
        task.set_editor_property('filename',str(path))
        task.set_editor_property('destination_path',folder)
        task.set_editor_property('destination_name',source['asset_name'])
        task.set_editor_property('automated', True)
        task.set_editor_property('replace_existing', True)
        task.set_editor_property('save', True)
        asset_tools.import_asset_tasks([task])
        texture = unreal.load_asset(f"{folder}/{source['asset_name']}")
        if not isinstance(texture,unreal.Texture2D):
            raise RuntimeError(f"Texture import failed: {path}")
        imported.append({'asset':texture.get_path_name(),'source_sha256':source['png_sha256']})
receipt=root.parent/'material-import.json'
receipt.write_text(json.dumps({'engine':unreal.SystemLibrary.get_engine_version(),'material':material.get_path_name(),'textures':imported},indent=2),encoding='utf-8')

