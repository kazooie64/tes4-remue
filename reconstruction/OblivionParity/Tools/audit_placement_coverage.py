"""Enumerate every winning placed ref and model path for the staged sample cells."""
import sqlite3,json,collections
from pathlib import Path
root=Path(r'C:\Dev\reverse-games\oblivion-research\19115871');out=Path(__file__).resolve().parents[1]/'Content/ParityData/Atlas';db=sqlite3.connect(root/'legacy/records.sqlite');db.row_factory=sqlite3.Row
idx=json.loads((out/'mesh-index.json').read_text());items=json.loads((out/'placed-items.json').read_text());item_refs={i['ref'] for c in items['cells'] for i in c['items']};atlas=json.loads((out/'world-atlas.json').read_text());portal_refs={p['ref'] for p in atlas['portals']};result=[]
for cell in idx['entries']:
 receipt=json.loads((out/cell['file'].replace('.bin','.json')).read_text());imported={r['ref'] for r in receipt['placements']};skipped={r['ref']:r['reason'] for r in receipt['skipped']}
 q='''select r.form_key ref,r.flags,base.signature kind,base.form_key base,base.id base_id from groups g join listed_winners r on r.group_id=g.id join links l on l.record_id=r.id and l.role='placed base' join listed_winners base on base.form_key=l.target_key where g.form_key=? order by r.form_key'''
 refs=[]
 for r in db.execute(q,(cell['cell'],)):
  paths=[x[0] for x in db.execute("select distinct a.path from asset_members a join asset_paths p on p.record_id=a.record_id and p.ordinal=a.ordinal where a.record_id=? and p.field='MODL' and lower(a.path) like '%.nif'",(r['base_id'],))]
  if r['flags']&0x20: status='deleted'
  elif r['flags']&0x800: status='initially_disabled'
  elif r['ref'] in imported:status='imported_legacy_model'
  elif r['ref'] in item_refs:status='imported_individual_item'
  elif r['ref'] in portal_refs:status='atlas_door_proxy'
  elif r['ref'] in skipped:status='skipped: '+skipped[r['ref']]
  elif r['kind']=='NPC_':status='unsupported_npc'
  elif r['kind']=='DOOR':status='unsupported_door_or_excluded'
  elif not paths:status='no_indexed_nif_model'
  else:status='model_available_not_imported_'+r['kind']
  refs.append(dict(ref=r['ref'],base=r['base'],signature=r['kind'],model_paths=paths,status=status))
 result.append(dict(cell=cell['cell'],counts=dict(collections.Counter(x['status'] for x in refs)),refs=refs))
(out/'placement-coverage.json').write_text(json.dumps(dict(build=19115871,description='Winning placed refs with indexed model paths; status is implementation coverage, not gameplay parity.',cells=result),indent=2));print(*[(c['cell'],c['counts']) for c in result],sep='\n')
