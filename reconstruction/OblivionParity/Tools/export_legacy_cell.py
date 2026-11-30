"""Pack source-hashed NIF architecture for an atlas CELL using archived winning placements.
Creates GLB-derived render/collision triangles, not the remaster's cooked collision.
"""
import argparse,hashlib,importlib.util,io,json,sqlite3,struct,sys,zipfile
from pathlib import Path
import numpy as np
ROOT=Path(r'C:\Dev\game-parity');ARCH=Path(r'C:\Dev\reverse-games\oblivion-research\19115871');LEG=ARCH/'legacy'
PROJECT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(LEG/'tools'))
from convert_nif import scene,NifFile
spec=importlib.util.spec_from_file_location('source_cell',ROOT/'scenarios/adrian-house/export_cell.py');m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
def glb_parts(raw):
 n=struct.unpack_from('<I',raw,12)[0];j=json.loads(raw[20:20+n]);pos=20+n;size=struct.unpack_from('<I',raw,pos)[0];binary=raw[pos+8:pos+8+size]
 def acc(i):
  a=j['accessors'][i];b=j['bufferViews'][a['bufferView']];dtype={5126:'<f4',5125:'<u4',5123:'<u2',5121:'u1'}[a['componentType']];n={'SCALAR':1,'VEC2':2,'VEC3':3}[a['type']];start=b.get('byteOffset',0)+a.get('byteOffset',0);stride=b.get('byteStride',np.dtype(dtype).itemsize*n)
  return np.ndarray((a['count'],n),dtype=dtype,buffer=binary,offset=start,strides=(stride,np.dtype(dtype).itemsize)).copy()
 parts=[]
 def walk(i,parent):
  node=j['nodes'][i]
  if any(k in node for k in ('translation','rotation','scale')): raise ValueError('unexpected glTF TRS')
  mat=parent@np.asarray(node.get('matrix',np.eye(4).ravel()),dtype='f8').reshape((4,4),order='F')
  if 'mesh' in node:
   for p in j['meshes'][node['mesh']]['primitives']:
    if p.get('mode',4)!=4:continue
    tex=j.get('materials',[])[p['material']].get('extras',{}).get('sourceTextures',[]) if 'material' in p else []; texture=next((x[1].replace('\\','/').lower() for x in tex if x[0]=='base_texture'),''); parts.append((acc(p['attributes']['POSITION']),acc(p['attributes']['NORMAL']) if 'NORMAL' in p['attributes'] else None,acc(p['attributes']['TEXCOORD_0']) if 'TEXCOORD_0' in p['attributes'] else None,acc(p['indices']).ravel(),mat,texture))
  for child in node.get('children',[]):walk(child,mat)
 for node in j['scenes'][j.get('scene',0)]['nodes']:walk(node,np.eye(4))
 return parts
p=argparse.ArgumentParser();p.add_argument('cell');p.add_argument('--label',required=True);a=p.parse_args()
atlas=json.loads((PROJECT/'Content/ParityData/Atlas/world-atlas.json').read_text()); links=atlas['portals']; matches=[v for v in links if v['cell']==a.cell]
if not matches:raise ValueError('Cell has no atlas source portal')
first=matches[0]['source'];origin=np.array([first[0],-first[1],first[2]])*1.42875;origin[2]-=110
c=sqlite3.connect(LEG/'records.sqlite');c.row_factory=sqlite3.Row;b=sqlite3.connect(LEG/'bsa.sqlite');port=sqlite3.connect(LEG/'port.sqlite')
q='''select r.form_key ref,r.flags,r.id,r.raw_form,r.offset,pl.name plugin,b.form_key base,b.edid,pa.x,pa.y,pa.z,pa.rx,pa.ry,pa.rz,am.archive,am.member_ordinal,am.path from groups g join listed_winners r on r.group_id=g.id join plugins pl on pl.id=r.plugin_id join links l on l.record_id=r.id and l.role='placed base' join listed_winners b on b.form_key=l.target_key join placements pa on pa.record_id=r.id join asset_members am on am.record_id=b.id join asset_paths ap on ap.record_id=b.id and ap.ordinal=am.ordinal where g.form_key=? and b.signature='STAT' and am.path like 'meshes/architecture/%' and ap.field='MODL' order by r.form_key,am.archive'''
vs=[];ii=[];textured=[];count=0;records=[];skipped=[];seen=set()
for row in c.execute(q,(a.cell,)):
 ref=row['ref'];
 if ref in seen:continue
 if row['flags']&(0x20|0x800) or c.execute("select 1 from fields where record_id=? and signature in ('XESP','XACT','SCRI')",(row['id'],)).fetchone():skipped.append(dict(ref=ref,reason='disabled/deleted or conditional'));continue
 zip_path=LEG/'output/bsa'/(row['archive']+'.zip');hit=b.execute('select sha256,zip_member from members where archive=? and ordinal=? and path=? and status=\'decoded\'',(row['archive'],row['member_ordinal'],row['path'])).fetchone()
 if not hit or not zip_path.exists():skipped.append(dict(ref=ref,reason='source BSA not materialized',archive=row['archive']));continue
 source_hash,member=hit
 with zipfile.ZipFile(zip_path) as z:raw=z.read(member)
 assert hashlib.sha256(raw).hexdigest()==source_hash
 blob,fmt,details=scene(NifFile.from_stream(io.BytesIO(raw)),row['path']);digest=hashlib.sha256(blob).hexdigest();expected=port.execute("select output_sha256 from assets where source_sha=? and kind='mesh' and status='converted'",(source_hash,)).fetchone()
 if not expected or expected[0]!=digest:raise ValueError('converted archive digest mismatch '+ref)
 # Default scale 1 is checked by absence of XSCL; other scale fields require source record decoding.
 if c.execute("select 1 from fields where record_id=? and signature='XSCL'",(row['id'],)).fetchone():skipped.append(dict(ref=ref,reason='scaled placement not yet decoded'));continue
 placement=dict(tes_position=[row['x'],row['y'],row['z']],tes_rotation=[row['rx'],row['ry'],row['rz']],scale=1.)
 matrix=m.legacy_matrix(placement)
 for xyz,normal,uv,tri,node,texture in glb_parts(blob):
  mat=matrix@node; v=np.column_stack((xyz,np.ones(len(xyz))))@mat.T; ue=v[:,[0,2,1]]*100-origin
  if normal is None:
   normal=np.zeros_like(xyz);aa,bb,cc=tri.reshape(-1,3).T;face=np.cross(xyz[bb]-xyz[aa],xyz[cc]-xyz[aa]);
   for corners in (aa,bb,cc):np.add.at(normal,corners,face)
  normal=(normal@np.linalg.pinv(mat[:3,:3]))[:,[0,2,1]];normal/=np.maximum(np.linalg.norm(normal,axis=1,keepdims=True),1e-12)
  if np.linalg.det(mat[:3,:3])<0:tri=tri.reshape(-1,3)[:,[0,2,1]].ravel()
  (textured if texture=='textures/architecture/anvil/anvilinterior/interiorfloorstone01.dds' else ii).append(tri.astype('<u4')+count);vs.append(np.column_stack((ue,normal,uv if uv is not None else np.zeros((len(xyz),2)))).astype('<f4'));count+=len(xyz)
 seen.add(ref);records.append(dict(ref=ref,base=row['base'],editor_id=row['edid'],record_offset=row['offset'],plugin=row['plugin'],nif_path=row['path'],nif_sha256=source_hash,glb_sha256=digest,placement=placement,details=details))
if not vs:raise ValueError('No recoverable architecture')
vertices=np.concatenate(vs); textured_indices=np.concatenate(textured) if textured else np.array([],dtype='<u4'); other_indices=np.concatenate(ii) if ii else np.array([],dtype='<u4');indices=np.concatenate((textured_indices,other_indices));out=PROJECT/'Content/ParityData/Atlas';out.mkdir(parents=True,exist_ok=True);binary=struct.pack('<4sIII',b'PWR3',len(vertices),len(indices),len(textured_indices))+vertices.tobytes()+indices.astype('<u4').tobytes();(out/(a.label+'.bin')).write_bytes(binary)
receipt=dict(cell=a.cell,label=a.label,origin_cm=origin.tolist(),vertices=len(vertices),triangles=len(indices)//3,textured_triangles=len(textured_indices)//3,diffuse_source='textures/architecture/anvil/anvilinterior/interiorfloorstone01.dds' if len(textured_indices) else None,bounds_min=vertices[:,:3].min(0).tolist(),bounds_max=vertices[:,:3].max(0).tolist(),binary_sha256=hashlib.sha256(binary).hexdigest(),placements=records,skipped=skipped,limits=['Original legacy NIF architecture; remastered cooked geometry is not recovered.','Triangle collision is generated from visible render geometry, not authored Havok.','Textures and shader materials are omitted.','Only unconditional static architecture with source BSA and unscaled placement is included.'])
(out/(a.label+'.json')).write_text(json.dumps(receipt,indent=2,allow_nan=False));print(json.dumps({k:receipt[k] for k in ('cell','label','vertices','triangles','bounds_min','bounds_max','binary_sha256')}))
