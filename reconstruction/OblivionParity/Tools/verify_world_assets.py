"""Audit packed mesh bounds and ingredient DATA against raw plugin bytes."""
import hashlib,json,math,sqlite3,struct,sys
from pathlib import Path
import numpy as np
PROJECT=Path(__file__).resolve().parents[1]; ROOT=Path(r'C:\Dev\game-parity');arch=Path(json.loads((ROOT/'games/oblivion-19115871/game.json').read_text())['input_root']);sys.path.insert(0,str(arch/'legacy/tools'))
from common import DATA_REL
from records import decoded_payload,origin,subfields
installed=Path(json.loads((arch/'state/source-inventory.json').read_text())['root'])/DATA_REL
c=sqlite3.connect(arch/'legacy/records.sqlite');c.row_factory=sqlite3.Row
folder=PROJECT/'Content/ParityData/Atlas';index=json.loads((folder/'mesh-index.json').read_text());items=json.loads((folder/'placed-items.json').read_text());results=[];plugin_hashes={}
for entry in index['entries']:
 name=entry['file'];b=(folder/name).read_bytes();desc=json.loads((folder/name.replace('.bin','.json')).read_text());magic,n,ni,nt,na=struct.unpack_from('<4sIIII',b)
 assert magic==b'PWR4' and len(b)==20+n*32+ni*4 and ni%3==nt%3==0 and hashlib.sha256(b).hexdigest()==desc['binary_sha256']
 vertices=np.frombuffer(b,dtype='<f4',count=n*8,offset=20).reshape(-1,8);tri=np.frombuffer(b,dtype='<u4',count=ni,offset=20+n*32)
 assert np.isfinite(vertices).all() and tri.max()<n and np.allclose(vertices[:,:3].min(0),desc['bounds_min']) and np.allclose(vertices[:,:3].max(0),desc['bounds_max'])
 counts=c.execute('''select count(*),sum(case when base.signature='STAT' then 1 else 0 end) from groups g join listed_winners r on r.group_id=g.id join links l on l.record_id=r.id and l.role='placed base' join listed_winners base on base.form_key=l.target_key where g.form_key=? and r.flags & 2080=0''',(entry['cell'],)).fetchone()
 results.append(dict(cell=entry['cell'],all_eligible_placed_refs=counts[0],stat_refs=counts[1],imported_legacy_placed_refs=len(desc['placements']),triangles=ni//3,textured_triangles=nt//3,bounds_min=desc['bounds_min'],bounds_max=desc['bounds_max'],binary_sha256=desc['binary_sha256']))
def fields(key):
 row=c.execute('select w.*,p.name,p.sha256 from listed_winners w join plugins p on p.id=w.plugin_id where w.form_key=?',(key,)).fetchone();path=installed/row['name']
 if row['name'] not in plugin_hashes:
  with path.open('rb') as f:actual=hashlib.file_digest(f,'sha256').hexdigest()
  assert actual==row['sha256'];plugin_hashes[row['name']]=actual
 with path.open('rb') as f:
  tag,n,flags,raw,_=struct.unpack('<4sIIII',f.read(20));data=decoded_payload(f.read(n),0,n,flags);masters=[data[p:p+k].rstrip(b'\0').decode('cp1252') for _,t,p,k in subfields(data) if t=='MAST']+[row['name']]
  f.seek(row['offset']);tag,n,flags,raw,_=struct.unpack('<4sIIII',f.read(20));assert origin(raw,masters)==key and tag.decode()==row['signature'];data=decoded_payload(f.read(n),0,n,flags)
  return {t:data[p:p+k] for _,t,p,k in subfields(data)},masters
def check_owner(data, masters, manifest, key, type_key):
 raw_owner = data.get('XOWN')
 owner = origin(struct.unpack('<I', raw_owner)[0], masters) if raw_owner is not None else ''
 assert owner == (manifest.get(key) or ''), (manifest.get('ref', manifest.get('cell')), key, owner)
 if type_key in manifest:
  owner_type = c.execute('select signature from listed_winners where form_key=?', (owner,)).fetchone() if owner else None
  assert (owner_type[0] if owner_type else '') == (manifest[type_key] or ''), (owner, type_key)
 return owner

for cell in items['cells']:
 fs,master=fields(cell['cell'])
 cell_owner=check_owner(fs,master,cell,'owner','owner_type')
 for item in cell['items']:
  fs,master=fields(item['ref'])
  ref_owner=check_owner(fs,master,item,'reference_owner','reference_owner_type')
  if 'effective_owner' in item:
   assert (ref_owner or cell_owner) == (item['effective_owner'] or ''), item['ref']
  assert origin(struct.unpack('<I',fs['NAME'])[0],master)==item['base'] and list(struct.unpack('<3f',fs['DATA'][:12]))==item['xyz']
  asset=folder/item['mesh']; blob=asset.read_bytes(); desc=json.loads(asset.with_suffix('.json').read_text()); magic,n,ni,nt,na=struct.unpack_from('<4sIIII',blob)
  assert magic==b'PWR4' and len(blob)==20+n*32+ni*4 and hashlib.sha256(blob).hexdigest()==desc['binary_sha256'] and len(desc['placements'])==1 and desc['placements'][0]['ref']==item['ref']
  indices=np.frombuffer(blob,dtype='<u4',count=ni,offset=20+n*32); assert indices.max()<n
report=dict(method='independent packed bounds/hash/index checks and direct winning plugin record reads; not gameplay verification',cells=results,source_items=sum(len(v['items']) for v in items['cells']),plugin_sha256=plugin_hashes)
(folder/'asset-audit.json').write_text(json.dumps(report,indent=2));print(json.dumps(report,indent=2))
