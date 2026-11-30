"""Export Tamriel winning LAND VHGT records; inspect source only, never edit archive."""
import hashlib, json, sqlite3, struct, sys
from pathlib import Path

ROOT=Path(r'C:/Dev/reverse-games/oblivion-research/19115871')
PROJECT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'legacy/tools'))
from records import decoded_payload, subfields

DATA=ROOT/'snapshot/OblivionRemastered/Content/Dev/ObvData/Data'
db=sqlite3.connect(ROOT/'legacy/records.sqlite'); db.row_factory=sqlite3.Row
sql="""select l.id,l.form_key,l.offset,l.stored_size,l.flags,p.name,p.sha256,g6.form_key cell
from listed_winners l join groups g9 on g9.id=l.group_id join groups g6 on g6.id=g9.parent
join groups g5 on g5.id=g6.parent join groups g4 on g4.id=g5.parent join groups g1 on g1.id=g4.parent
join plugins p on p.id=l.plugin_id where l.signature='LAND' and g1.kind=1 and g1.form_key='Oblivion.esm:00003C'"""
lands=list(db.execute(sql))
cells={r['form_key']:r for r in db.execute("select r.form_key,r.offset,r.stored_size,r.flags,p.name,p.sha256 from listed_winners r join plugins p on p.id=r.plugin_id where r.signature='CELL'")}
digests={r['name']:r['sha256'] for r in lands}
for r in lands:
    if r['cell'] not in cells: raise ValueError('Missing winning CELL '+r['cell'])
    cell=cells[r['cell']]; digests[cell['name']]=cell['sha256']
streams={}
install=Path(json.loads((ROOT/'state/snapshot-manifest.json').read_text())['source'])/'OblivionRemastered/Content/Dev/ObvData/Data'
for name,digest in digests.items():
    path=DATA/name if (DATA/name).is_file() else install/name
    f=path.open('rb'); assert hashlib.file_digest(f,'sha256').hexdigest()==digest, name
    streams[name]=f

def field(row,wanted,signature):
    f=streams[row['name']]; f.seek(row['offset']); tag,size,flags,form,_=struct.unpack('<4sIIII',f.read(20))
    assert tag==signature and size==row['stored_size'] and flags==row['flags']
    b=decoded_payload(f.read(size),0,size,flags)
    found=[b[o:o+n] for _,name,o,n in subfields(b) if name==wanted]
    assert len(found)==1,(row['form_key'],wanted,len(found))
    return found[0]

records=[]; seen=set(); missing=[]
for land in lands:
    cell=cells[land['cell']]
    try: xy=field(cell,'XCLC',b'CELL')
    except AssertionError: missing.append(land['cell']); continue
    assert len(xy)>=8; x,y=struct.unpack_from('<ii',xy)
    if (x,y) in seen: raise ValueError(('duplicate xy',x,y))
    seen.add((x,y)); vhgt=field(land,'VHGT',b'LAND'); assert len(vhgt)==1096
    records.append((x,y,vhgt[:1093],land['form_key'],land['name'],land['offset'],hashlib.sha256(vhgt).hexdigest(),land['cell']))
records.sort()
out=PROJECT/'Content/ParityData/tamriel-land.ptl'; out.parent.mkdir(parents=True,exist_ok=True)
with out.open('wb') as f:
    f.write(struct.pack('<4sI',b'PTL1',len(records)))
    for x,y,v,*_ in records: f.write(struct.pack('<ii',x,y));f.write(v)
receipt={'build':19115871,'world':'Oblivion.esm:00003C','format':'PTL1: int32 x,y, float32 initial height offset, 1089 signed deltas; 33x33 TES vertices, 128 TES units spacing, cumulative heights * 8',
         'plugin_sha256':digests,'count':len(records),'missing_cell_xclc':missing,'sha256':hashlib.sha256(out.read_bytes()).hexdigest(),
         'terrain_coordinates':'TES x,-y,z times 1.42875 UE cm; runtime origin is separately specified',
         'records':[{'x':x,'y':y,'form':form,'plugin':plugin,'offset':off,'vhgt_sha256':sha,'cell':cell} for x,y,v,form,plugin,off,sha,cell in records]}
(out.parent/'tamriel-land-receipt.json').write_text(json.dumps(receipt,indent=2),encoding='utf-8')
print('LAND tiles',len(records),'missing cell coordinates',len(missing),'bytes',out.stat().st_size,'sha256',receipt['sha256'])
for f in streams.values():f.close()
