"""Pack source-hashed NIF architecture for an atlas CELL using archived winning placements.
Creates GLB-derived render/collision triangles, not the remaster's cooked collision.
"""
import argparse,hashlib,importlib.util,io,json,sqlite3,struct,sys,zipfile
from functools import lru_cache
from pathlib import Path
import numpy as np
pre=argparse.ArgumentParser(add_help=False);pre.add_argument('--archive',type=Path,default=Path(r'C:\Dev\reverse-games\oblivion-research\19115871'));pre.add_argument('--source-root',type=Path,default=Path(r'C:\Dev\game-parity'));source,_=pre.parse_known_args()
ROOT=source.source_root.resolve();ARCH=source.archive.resolve();LEG=ARCH/'legacy'
PROJECT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(LEG/'tools'))
from convert_nif import scene,NifFile
from records import decoded_payload,origin as form_origin,subfields
from common import DATA_REL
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
p=argparse.ArgumentParser(parents=[pre]);p.add_argument('cell');p.add_argument('--label',required=True);p.add_argument('--out',type=Path,required=True);p.add_argument('--item-ref');a=p.parse_args()
atlas=json.loads((PROJECT/'Content/ParityData/Atlas/world-atlas.json').read_text()); links=atlas['portals']; matches=[v for v in links if v['cell']==a.cell]
if not matches:raise ValueError('Cell has no atlas source portal')
first=matches[0]['source'];origin=np.array([first[0],-first[1],first[2]])*1.42875;origin[2]-=110
c=sqlite3.connect(LEG/'records.sqlite');c.row_factory=sqlite3.Row;b=sqlite3.connect(LEG/'bsa.sqlite');port=sqlite3.connect(LEG/'port.sqlite')
q='''select r.form_key ref,r.flags,r.id,r.raw_form,r.offset,pl.name plugin,pl.sha256 plugin_sha,b.form_key base,b.edid,b.signature base_type,pa.x,pa.y,pa.z,pa.rx,pa.ry,pa.rz,am.archive,am.member_ordinal,am.path from groups g join listed_winners r on r.group_id=g.id join plugins pl on pl.id=r.plugin_id join links l on l.record_id=r.id and l.role='placed base' join listed_winners b on b.form_key=l.target_key join placements pa on pa.record_id=r.id join asset_members am on am.record_id=b.id join asset_paths ap on ap.record_id=b.id and ap.ordinal=am.ordinal where g.form_key=? and b.signature in ('STAT','FURN','CONT','LIGH','DOOR') and am.path like '%.nif' and am.path not like '%marker%' and ap.field='MODL' order by r.form_key,am.archive'''
if a.item_ref: q=q.replace("b.signature in ('STAT','FURN','CONT','LIGH','DOOR')","b.signature='INGR' and r.form_key=?")
vs=[];ii=[];textured=[];props=[];count=0;records=[];skipped=[];seen=set()
installed=Path(json.loads((ARCH/'state/source-inventory.json').read_text())['root'])/DATA_REL
@lru_cache(None)
def plugin(name,digest):
 path=installed/name
 with path.open('rb') as f:
  assert hashlib.file_digest(f,'sha256').hexdigest()==digest;f.seek(0);tag,n,flags,_,_=struct.unpack('<4sIIII',f.read(20));d=decoded_payload(f.read(n),0,n,flags)
 return path,[d[pos:pos+size].rstrip(b'\0').decode('cp1252') for _,typ,pos,size in subfields(d) if typ=='MAST']+[name]
def scale(row):
 path,masters=plugin(row['plugin'],row['plugin_sha'])
 with path.open('rb') as f:
  f.seek(row['offset']);tag,n,flags,raw,_=struct.unpack('<4sIIII',f.read(20));assert form_origin(raw,masters)==row['ref'];data=decoded_payload(f.read(n),0,n,flags)
  fs={typ:data[pos:pos+size] for _,typ,pos,size in subfields(data)}
  return struct.unpack('<f',fs['XSCL'])[0] if 'XSCL' in fs else 1.
@lru_cache(None)
def convert(arc,member,source_hash,name):
 with zipfile.ZipFile(LEG/'output/bsa'/(arc+'.zip')) as z: raw=z.read(member)
 assert hashlib.sha256(raw).hexdigest()==source_hash
 blob,fmt,details=scene(NifFile.from_stream(io.BytesIO(raw)),name);digest=hashlib.sha256(blob).hexdigest();expected=port.execute("select output_sha256 from assets where source_sha=? and kind='mesh' and status='converted'",(source_hash,)).fetchone()
 if not expected or expected[0]!=digest:raise ValueError('converted archive digest mismatch '+name)
 return blob,digest,details

for row in c.execute(q,(a.cell,a.item_ref) if a.item_ref else (a.cell,)):
 ref=row['ref'];
 if ref in seen:continue
 if row['base_type']=='DOOR' and not any(x['ref']==ref for x in matches): skipped.append(dict(ref=ref,reason='door outside filtered atlas'));continue
 if row['flags']&(0x20|0x800) or c.execute("select 1 from fields where record_id=? and signature in ('XESP','XACT','SCRI')",(row['id'],)).fetchone():skipped.append(dict(ref=ref,reason='disabled/deleted or conditional'));continue
 zip_path=LEG/'output/bsa'/(row['archive']+'.zip');hit=b.execute('select sha256,zip_member from members where archive=? and ordinal=? and path=? and status=\'decoded\'',(row['archive'],row['member_ordinal'],row['path'])).fetchone()
 if not hit or not zip_path.exists():skipped.append(dict(ref=ref,reason='source BSA not materialized',archive=row['archive']));continue
 source_hash,member=hit
 try: blob,digest,details=convert(row['archive'],member,source_hash,row['path']); factor=scale(row)
 except Exception as e: skipped.append(dict(ref=ref,reason='conversion: '+str(e)));continue
 placement=dict(tes_position=[row['x'],row['y'],row['z']],tes_rotation=[row['rx'],row['ry'],row['rz']],scale=factor)
 matrix=m.legacy_matrix(placement); segments=[]
 for xyz,normal,uv,tri,node,texture in glb_parts(blob):
  mat=matrix@node; v=np.column_stack((xyz,np.ones(len(xyz))))@mat.T; ue=v[:,[0,2,1]]*100-origin
  if normal is None:
   normal=np.zeros_like(xyz);aa,bb,cc=tri.reshape(-1,3).T;face=np.cross(xyz[bb]-xyz[aa],xyz[cc]-xyz[aa]);
   for corners in (aa,bb,cc):np.add.at(normal,corners,face)
  normal=(normal@np.linalg.pinv(mat[:3,:3]))[:,[0,2,1]];normal/=np.maximum(np.linalg.norm(normal,axis=1,keepdims=True),1e-12)
  if np.linalg.det(mat[:3,:3])<0:tri=tri.reshape(-1,3)[:,[0,2,1]].ravel()
  bucket=0 if row['base_type']=='STAT' and row['path'].startswith('meshes/architecture/') and texture=='textures/architecture/anvil/anvilinterior/interiorfloorstone01.dds' else 1 if row['base_type']=='STAT' and row['path'].startswith('meshes/architecture/') else 2
  group=(textured,ii,props)[bucket]; segments.append(dict(section=bucket,index_start=sum(len(x) for x in group),index_count=len(tri),vertex_start=count,vertex_count=len(xyz)))
  group.append(tri.astype('<u4')+count);vs.append(np.column_stack((ue,normal,uv if uv is not None else np.zeros((len(xyz),2)))).astype('<f4'));count+=len(xyz)
 seen.add(ref);records.append(dict(ref=ref,base=row['base'],signature=row['base_type'],editor_id=row['edid'],record_offset=row['offset'],plugin=row['plugin'],nif_path=row['path'],nif_sha256=source_hash,glb_sha256=digest,placement=placement,segments=segments,details=details))
if not vs:raise ValueError('No recoverable architecture: '+str(skipped[:8]))
vertices=np.concatenate(vs); textured_indices=np.concatenate(textured) if textured else np.array([],dtype='<u4'); other_indices=np.concatenate(ii) if ii else np.array([],dtype='<u4');prop_indices=np.concatenate(props) if props else np.array([],dtype='<u4');indices=np.concatenate((textured_indices,other_indices,prop_indices));out=a.out;out.mkdir(parents=True,exist_ok=True);binary=struct.pack('<4sIIII',b'PWR4',len(vertices),len(indices),len(textured_indices),len(other_indices))+vertices.tobytes()+indices.astype('<u4').tobytes();(out/(a.label+'.bin')).write_bytes(binary)
receipt=dict(cell=a.cell,label=a.label,origin_cm=origin.tolist(),vertices=len(vertices),triangles=len(indices)//3,textured_triangles=len(textured_indices)//3,architecture_triangles=(len(textured_indices)+len(other_indices))//3,prop_triangles=len(prop_indices)//3,diffuse_source='textures/architecture/anvil/anvilinterior/interiorfloorstone01.dds' if len(textured_indices) else None,bounds_min=vertices[:,:3].min(0).tolist(),bounds_max=vertices[:,:3].max(0).tolist(),binary_sha256=hashlib.sha256(binary).hexdigest(),placements=records,skipped=skipped,limits=['Original legacy NIF architecture; remastered cooked geometry is not recovered.','Triangle collision is generated from visible render geometry, not authored Havok.','Textures and shader materials are omitted.','Only unconditional selected references with source BSA and supported transforms are included; props do not have runtime collision.'])
(out/(a.label+'.json')).write_text(json.dumps(receipt,indent=2,allow_nan=False));print(json.dumps({k:receipt[k] for k in ('cell','label','vertices','triangles','bounds_min','bounds_max','binary_sha256')}))



