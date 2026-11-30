"""Recover available cooked-map component placements for any named interior cell.
Requires the locally archived build-19115871 catalog and existing offline decoder.
"""
import argparse, importlib.util, json, sys
from pathlib import Path
import numpy as np
ROOT=Path(r'C:\Dev\game-parity')
spec=importlib.util.spec_from_file_location('source_cell',ROOT/'scenarios/adrian-house/export_cell.py'); m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
ARCHIVE=Path(r'C:\Dev\reverse-games\oblivion-research\19115871'); CATALOG=Path(r'C:\Dev\tes4-remue\catalog')
class General(m.Extractor):
 def records(self):
  sql='''select r.*, p.name as plugin, l.target_key as basekey, a.x,a.y,a.z,a.rx,a.ry,a.rz, rr.engine_guid_words as guid from groups g join listed_winners r on r.group_id=g.id join placements a on a.record_id=r.id join plugins p on r.plugin_id=p.id join links l on l.record_id=r.id and l.role='placed base' left join remaster_refs rr on rr.record_id=r.id where g.form_key=? order by r.form_key'''
  for row in self.c.execute(sql,(m.KEY,)):
   if row['flags'] & (0x20|0x800): continue
   base=self.c.execute('select * from listed_winners where form_key=?',(row['basekey'],)).fetchone()
   if not base: continue
   ref=row['raw_form']; pos=[row[k] for k in ('x','y','z','rx','ry','rz')]
   scale_data=self.field(row,'XSCL');scale=m.struct.unpack('<f',scale_data)[0] if scale_data else 1
   path=self.c.execute("select a.path from asset_members a join asset_paths p on p.record_id=a.record_id and p.ordinal=a.ordinal where a.record_id=? and p.field='MODL' limit 1",(base['id'],)).fetchone(); path=path[0].lower() if path else ''
   role='architecture' if path.startswith('architecture/') or path.startswith('meshes/architecture/') or 'dungeons/' in path else 'furniture'
   self.places[ref]=dict(ref_id=ref,base_id=base['raw_form'],editor_id=base['edid'],name=base['full_name'] or base['edid'] or ref,role=role,signature=base['signature'],position=m.game_position(pos[:3]),tes_position=pos[:3],tes_rotation=pos[3:],scale=scale,record_id=row['id'],plugin=row['plugin'],record_offset=row['offset'])
   if row['guid']:self.guid_to_ref[row['guid']]=ref
 def actor_map(self):
  owner={}
  for idx,row in self.members.items():
   if not row['name'].startswith('BP_'):continue
   try:
    kind,f=self.obj(m.MAP,idx);root=self.local_index(f.get('RootComponent'))
    if root is None:continue
    loc=self.matrix(root)[:3,3];rr=self.local_index(f.get('TESRefComponent'));guid=self.obj(m.MAP,rr)[1].get('Guid','').replace('-','') if rr is not None else ''
    ref=self.guid_to_ref.get(guid);method='matched 128-bit UE/TES GUID'
    if not ref:
     base=kind.removeprefix('BP_').removesuffix('_C');choices=sorted((np.linalg.norm(np.array(x['position'])*100-m.SWAP[:3,:3]@loc),k) for k,x in self.places.items() if x['editor_id']==base)
     if choices and choices[0][0]<0.1 and (len(choices)==1 or choices[1][0]-choices[0][0]>1):ref=choices[0][1];method='unique same base editor ID and 1mm position'
    if ref:
     err=float(np.linalg.norm(m.SWAP[:3,:3]@loc/100-self.places[ref]['position'])); self.xy_checks.append(dict(ref=ref,actor_index=idx,root_index=root,join=method,error_m=err));owner[idx]=ref
   except (ValueError,KeyError,TypeError,IndexError) as e:self.skipped.append(dict(name=row['name'],reason='actor: '+str(e)))
  return owner
 def cooked(self,actors):
  for idx,row in self.members.items():
   try:
    kind,_=self.obj(m.MAP,idx)
    if kind not in ('StaticMeshComponent','InstancedStaticMeshComponent'):continue
    actor=int.from_bytes(row['outer_id'],'little')
    if actor not in actors:continue
    ref=actors[actor];f=self.merged(idx);sm=f.get('StaticMesh')
    if not sm or f.get('bHiddenInGame') or f.get('bVisible') is False:continue
    mesh=self.register_mesh(sm)
    if not mesh:continue
    if '/ArtOriginal/' in self.meshes[mesh]['source'] and self.places[ref]['role']=='architecture':continue
    matrices=list(self.instanced(idx)) if kind=='InstancedStaticMeshComponent' else [np.eye(4)]
    for j,t in enumerate(matrices):self.add(mesh,m.ue_to_gltf(self.matrix(idx)@t),ref,row['name'],self.places[ref]['role'],False,dict(map_ordinal=m.MAP,actor_index=actor,component_index=idx,instance=j if kind.startswith('Instanced') else None))
   except (ValueError,KeyError,TypeError,IndexError,m.struct.error) as e:self.skipped.append(dict(name=row['name'],reason='component: '+str(e)))
 def run_general(self):
  self.records();actors=self.actor_map();self.cooked(actors);self.publish_meshes()
  cell=dict(schema=1,build=19115871,editor_id=m.CELL,cell_id=m.KEY,map=dict(package=self.mapname,ordinal=m.MAP),placements=list(self.places.values()),visuals=self.visuals,meshes=self.meshes,coordinates='GLTF x,y,z metres; placement matrix column-major; UE coordinates x,z,y times 100')
  raw=m.json_bytes(cell);m.write(self.output/'cell.json',raw)
  m.write(self.output/'extraction.json',m.json_bytes(dict(cell_sha256=m.sha(raw),build=19115871,map_ordinal=m.MAP,spatial_anchors=self.xy_checks,instances=self.instance_checks,skipped=self.skipped,coverage=dict(placements=len(self.places),matched_actors=len(actors),visuals=len(self.visuals),meshes=len(self.meshes)),limitations=['Base cooked map actors with resolved TES placements only. Material, textures, native collision and sublevels omitted.','Instancing layouts that do not match validated template are skipped.'])))
  print(json.dumps(dict(cell=m.KEY,placements=len(self.places),actors=len(actors),visuals=len(self.visuals),meshes=len(self.meshes),anchors=len(self.xy_checks),skipped=len(self.skipped))))
p=argparse.ArgumentParser();p.add_argument('--key',required=True);p.add_argument('--editor',required=True);p.add_argument('--map',type=int,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args();m.KEY=a.key;m.CELL=a.editor;m.MAP=a.map
General(ARCHIVE,CATALOG,a.output.resolve()).run_general()

