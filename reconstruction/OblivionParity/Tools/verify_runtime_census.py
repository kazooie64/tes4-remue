"""Independently verify packaged-game census against source PWR4 and reference receipts.
Usage: python verify_runtime_census.py CENSUS.json [--atlas DIRECTORY]
"""
import argparse,collections,hashlib,json,struct,sys
from pathlib import Path
p=argparse.ArgumentParser();p.add_argument('report',type=Path);p.add_argument('--atlas',type=Path,default=Path(__file__).resolve().parents[1]/'Content/ParityData/Atlas');a=p.parse_args()
r=json.loads(a.report.read_text(encoding='utf-8-sig'));coverage=json.loads((a.atlas/'placement-coverage.json').read_text());expected={c['cell']:c for c in coverage['cells']};errors=[];counts={}
def fail(message):errors.append(message)
def binary(file):
 data=(a.atlas/file).read_bytes();magic,n,m,t,k=struct.unpack_from('<4sIIII',data);assert magic==b'PWR4' and len(data)==20+32*n+4*m
 vertices=data[20:20+32*n];indices=data[20+32*n:];return n,(t,k,m-t-k),vertices,indices
for cell in r.get('cells',[]):
 key=cell['cell'];source=expected.get(key)
 if not source:fail('unexpected cell '+key);continue
 if not cell['travel_success'] or cell['current_cell']!='Atlas:'+key:fail('travel failed '+key)
 refs={x['ref']:x for x in cell['refs']};wanted={x['ref']:x for x in source['refs']}
 if len(refs)!=len(cell['refs']) or set(refs)!=set(wanted):fail('reference census mismatch '+key)
 sections={(s['file'],s['section']):s for s in cell['sections']}; verified=set()
 for (file,slot),section in sections.items():
  try:
   n,lens,v,idx=binary(file); start=sum(lens[:slot])*4; length=lens[slot]*4
   ev=v if lens[slot] else b''; ei=idx[start:start+length]
   if section['vertices']!=(n if lens[slot] else 0) or section['indices']!=lens[slot] or section['vertex_sha1']!=hashlib.sha1(ev).hexdigest() or section['index_sha1']!=hashlib.sha1(ei).hexdigest(): fail(f'section mismatch {key} {file} {slot}')
   else:verified.add((file,slot))
  except Exception as e:fail(f'section exception {key} {file} {slot}: {e}')
 for ref,row in refs.items():
  src=wanted.get(ref)
  if not src:continue
  if row['source_status']!=src['status'] or row['base']!=src['base']:fail(f'source identity {key} {ref}')
  if row['submitted']:
   file=row['file']; receipt=json.loads((a.atlas/file.replace('.bin','.json')).read_text());rec=next((x for x in receipt['placements'] if x['ref']==ref),None)
   if rec is None or rec.get('segments')!=row.get('segments'):fail(f'placement segment mapping {key} {ref}');continue
   n,lens,v,idx=binary(file)
   for seg in rec['segments']:
    slot=seg['section'];start=seg['index_start'];num=seg['index_count'];vstart=seg['vertex_start'];vcount=seg['vertex_count']
    if (file,slot) not in verified or start<0 or start+num>lens[slot] or vstart<0 or vstart+vcount>n:fail(f'bad segment {key} {ref}');continue
    offset=4*(sum(lens[:slot])+start); vals=struct.unpack_from('<'+'I'*num,idx,offset)
    if any(i<vstart or i>=vstart+vcount for i in vals):fail(f'indices outside per-ref vertices {key} {ref}')
  elif src['status'] in ('imported_legacy_model','imported_individual_item'):
   fail(f'imported reference not submitted {key} {ref}: {row["runtime_status"]}')
 counts[key]=dict(collections.Counter(x['runtime_status'] for x in refs.values()))
if not r.get('inputs_loaded') or set(expected)!={c['cell'] for c in r.get('cells',[])}:fail('missing inputs or sample cell')
print(json.dumps({'pass':not errors,'runtime_report':str(a.report),'counts':counts,'errors':errors,'meaning':'Exact submitted buffers and visibility flags only; camera occlusion not measured.'},indent=2));sys.exit(bool(errors))
