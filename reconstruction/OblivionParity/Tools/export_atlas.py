"""Export conservative build-19115871 winning teleport references from source plugins.
Do not infer runtime availability from this static atlas: scripts and world conditions are excluded where detectable.
"""
from collections import Counter
from contextlib import ExitStack
from functools import lru_cache
import hashlib,json,math,sqlite3,struct,sys
from pathlib import Path
ROOT=Path(r'C:\Dev\game-parity'); GAME=ROOT/'games/oblivion-19115871'
ARCHIVE=Path(json.loads((GAME/'game.json').read_text())['input_root'])
sys.path.insert(0,str(ARCHIVE/'legacy/tools'))
from common import DATA_REL
from records import decoded_payload,origin,subfields
INSTALLED=Path(json.loads((ARCHIVE/'state/source-inventory.json').read_text())['root'])/DATA_REL
OUT=Path(__file__).resolve().parents[1]/'Content/ParityData/Atlas'; OUT.mkdir(parents=True,exist_ok=True)
assert str(json.loads((ARCHIVE/'state/snapshot-manifest.json').read_text())['steam_build'])=='19115871'
with ExitStack() as stack:
 db=stack.enter_context(sqlite3.connect((ARCHIVE/'legacy/records.sqlite').as_uri()+'?mode=ro',uri=True)); db.row_factory=sqlite3.Row
 digests={}
 @lru_cache(None)
 def plug(name,digest):
  f=stack.enter_context((INSTALLED/name).open('rb')); actual=hashlib.file_digest(f,'sha256').hexdigest()
  if actual!=digest: raise ValueError('hash mismatch '+name)
  digests[name]=digest; f.seek(0);tag,size,flags,form,_=struct.unpack('<4sIIII',f.read(20)); assert (tag,form)==(b'TES4',0)
  data=decoded_payload(f.read(size),0,size,flags)
  masters=[data[p:p+n].rstrip(b'\0').decode('cp1252') for _,t,p,n in subfields(data) if t=='MAST']+[name]
  return f,masters
 @lru_cache(None)
 def rec(key):
  row=db.execute('''select w.*,p.name,p.sha256,g.offset group_offset,g.form_key parent_key from listed_winners w join plugins p on p.id=w.plugin_id left join groups g on w.group_id=g.id where w.form_key=?''',(key,)).fetchone()
  if row is None:return None
  f,masters=plug(row['name'],row['sha256']);f.seek(row['offset']);tag,size,flags,form,_=struct.unpack('<4sIIII',f.read(20))
  if (tag.decode(),size,flags,origin(form,masters)) != (row['signature'],row['stored_size'],row['flags'],key): raise ValueError('identity mismatch '+key)
  data=decoded_payload(f.read(size),0,size,flags); fields={t:data[p:p+n] for _,t,p,n in subfields(data)}
  if row['signature']=='REFR' and row['parent_key']:
   f.seek(row['group_offset']);g,_,cell,kind,_=struct.unpack('<4sIIII',f.read(20))
   if g!=b'GRUP' or kind not in (8,9,10) or origin(cell,masters)!=row['parent_key']: raise ValueError('parent mismatch '+key)
  return dict(key=key,signature=row['signature'],flags=flags,parent=row['parent_key'],plugin=row['name'],offset=row['offset'],fields=fields,masters=masters,edid=row['edid'] or '',name=row['full_name'] or '')
 def form(r,field):return origin(struct.unpack_from('<I',r['fields'][field])[0],r['masters'])
 def bad(r):
  if r is None:return 'missing_record'
  if r['flags']&0x20:return 'deleted'
  if r['flags']&0x800:return 'initially_disabled'
  if 'XESP' in r['fields']:return 'enable_parent'
  if 'XLOC' in r['fields']:return 'locked_or_lock_data'
  if any(f in r['fields'] for f in ('SCRI','XACT','XRTM')):return 'script_or_activation_condition'
  return None
 counts=Counter(); accepted=[]
 rows=list(db.execute("select w.form_key from links l join listed_winners w on w.id=l.record_id where l.role='teleport door' order by w.form_key"))
 for row in rows:
  r=rec(row[0]); why=bad(r)
  if why:counts[why]+=1;continue
  fields=r['fields']
  if not all(x in fields for x in ('XTEL','DATA','NAME')) or len(fields['XTEL'])<28 or len(fields['DATA'])<24: counts['malformed']+=1;continue
  dest=rec(form(r,'XTEL')); why=bad(dest)
  if why:counts['destination_'+why]+=1;continue
  if dest['signature']!='REFR' or not dest['parent'] or not r['parent']:counts['destination_not_placed']+=1;continue
  cell=rec(r['parent']); dcell=rec(dest['parent']); base=rec(form(r,'NAME'))
  if not cell or not dcell or cell['signature']!='CELL' or dcell['signature']!='CELL':counts['missing_cell']+=1;continue
  if bad(cell) or bad(dcell):counts['disabled_or_deleted_cell']+=1;continue
  if not base or base['signature']!='DOOR' or bad(base):counts['unsupported_base']+=1;continue
  destbase=rec(form(dest,'NAME')) if 'NAME' in dest['fields'] else None
  if not destbase or destbase['signature']!='DOOR' or bad(destbase):counts['destination_unsupported_base']+=1;continue
  p=struct.unpack('<6f',fields['DATA'][:24]); arrival=struct.unpack('<6f',fields['XTEL'][4:28])
  if not all(math.isfinite(x) and abs(x)<1e8 for x in (*p,*arrival)):counts['nonfinite_or_out_of_range']+=1;continue
  accepted.append(dict(ref=r['key'],base=base['key'],cell=cell['key'],cell_name=cell['edid'] or cell['name'],destination_ref=dest['key'],destination_cell=dcell['key'],destination_name=dcell['edid'] or dcell['name'],source=list(p),arrival=list(arrival),plugin=r['plugin'],offset=r['offset'],destination_plugin=dest['plugin'],destination_offset=dest['offset']))
 counts['accepted']=len(accepted)
 atlas=dict(schema=1,build=19115871,coordinate_contract='TES x/-y/z times 1.42875 gives UE cm; UE yaw is TES yaw in degrees minus 90',limitations=['Static records only; XESP, XLOC, deleted, initially disabled and directly scripted/conditional records excluded.','Other quest, package, script, worldspace, streaming and activation conditions may exist and are not modeled.','Proxy rooms are navigation inspection spaces, not source geometry.'],plugins=digests,counts=dict(counts),portals=accepted)
 (OUT/'world-atlas.json').write_text(json.dumps(atlas,separators=(',',':'),allow_nan=False),encoding='utf8')
 # Independent raw-offset checks on distinct reciprocal pairs, withheld from these checks until after atlas construction.
 byref={p['ref']:p for p in accepted};pairs=[]
 # Distinct, named holdout areas (Battlehorn, Cheydinhal, Bruma and Anvil).
 for key in ('DLCBattlehornCastle.esp:0011A0','Oblivion.esm:003894','Oblivion.esm:00505C','Oblivion.esm:00967D'):
  p=byref[key]; q=byref[p['destination_ref']]
  assert q['destination_ref']==p['ref'] and p['cell']!=p['destination_cell']
  pairs.append((p,q))
 assert len(pairs)==4
 hold=[]
 for pair in pairs:
  checks=[]
  for p in pair:
   # Reread source bytes independently, not the rec cache or decoded fields.
   row=db.execute('select p.name,p.sha256,w.offset from listed_winners w join plugins p on p.id=w.plugin_id where w.form_key=?',(p['ref'],)).fetchone(); f,masters=plug(row['name'],row['sha256']);f.seek(row['offset']); tag,n,flags,raw,_=struct.unpack('<4sIIII',f.read(20)); data=decoded_payload(f.read(n),0,n,flags)
   fields={t:data[o:o+k] for _,t,o,k in subfields(data)}; source=struct.unpack('<6f',fields['DATA'][:24]); x=fields['XTEL'];destkey=origin(struct.unpack_from('<I',x)[0],masters);arrival=struct.unpack('<6f',x[4:28])
   assert tag==b'REFR' and origin(raw,masters)==p['ref'] and destkey==p['destination_ref'] and list(source)==p['source'] and list(arrival)==p['arrival']
   checks.append(dict(ref=p['ref'],cell=p['cell'],destination_ref=destkey,destination_cell=p['destination_cell'],source=list(source),arrival=list(arrival),plugin=row['name'],offset=row['offset']))
  hold.append(checks)
 (OUT/'validation-holdouts.json').write_text(json.dumps(dict(method='independent raw-offset reread after extraction; reciprocal pairs in Battlehorn, Cheydinhal, Bruma and Anvil',pairs=hold),indent=2,allow_nan=False),encoding='utf8')
 print(json.dumps(dict(counts=counts,cells=len({p['cell'] for p in accepted}),plugins=digests,holdout_pairs=len(hold)),indent=2))
