"""Independently reread eight holdout REFRs and calculate inspection-cell arrivals."""
import json,math,struct,sys,sqlite3
from pathlib import Path
ROOT=Path(r'C:\Dev\game-parity'); archive=Path(json.loads((ROOT/'games/oblivion-19115871/game.json').read_text())['input_root'])
sys.path.insert(0,str(archive/'legacy/tools'))
from common import DATA_REL
from records import decoded_payload,origin,subfields
installed=Path(json.loads((archive/'state/source-inventory.json').read_text())['root'])/DATA_REL
folder=Path(__file__).resolve().parents[1]/'Content/ParityData/Atlas'
a=json.loads((folder/'world-atlas.json').read_text()); hold=json.loads((folder/'validation-holdouts.json').read_text())
def ue(v):return [v[0]*1.42875,-v[1]*1.42875,v[2]*1.42875]
origins={}
for p in a['portals']:
 if p['cell'] not in origins:
  v=ue(p['source']);origins[p['cell']]=[v[0],v[1],v[2]-110]
for p in a['portals']:
 if p['destination_cell'] not in origins:
  v=ue(p['arrival']);origins[p['destination_cell']]=[v[0],v[1],v[2]-96]
byref={p['ref']:p for p in a['portals']};out=[]
for pair in hold['pairs']:
 for item in pair:
  with (installed/item['plugin']).open('rb') as f:
   tag,n,flags,raw,_=struct.unpack('<4sIIII',f.read(20)); data=decoded_payload(f.read(n),0,n,flags)
   masters=[data[p:p+k].rstrip(b'\0').decode('cp1252') for _,t,p,k in subfields(data) if t=='MAST']+[item['plugin']]
   f.seek(item['offset']);tag,n,flags,raw,_=struct.unpack('<4sIIII',f.read(20));data=decoded_payload(f.read(n),0,n,flags)
   fields={t:data[p:p+k] for _,t,p,k in subfields(data)}
   ident=origin(raw,masters); dest=origin(struct.unpack_from('<I',fields['XTEL'])[0],masters)
   src=struct.unpack('<6f',fields['DATA'][:24]); arrival=struct.unpack('<6f',fields['XTEL'][4:28]); p=byref[ident]
   assert ident==item['ref'] and dest==item['destination_ref'] and list(src)==p['source'] and list(arrival)==p['arrival']
   origin_cm=origins[p['destination_cell']]; world=ue(arrival); local=[world[0]-origin_cm[0],world[1]-origin_cm[1],world[2]-origin_cm[2]+90]
   out.append(dict(source_ref=ident,destination_ref=dest,source_cell=p['cell'],destination_cell=p['destination_cell'],destination_origin_cm=origin_cm,arrival_world_cm=world,expected_pawn_center_cm=local,expected_yaw_degrees=math.degrees(arrival[5])-90))
(folder/'route-expectations.json').write_text(json.dumps(dict(method='independent raw plugin offset reread; conversion and runtime rebase calculations; not a running-game test',routes=out),indent=2),encoding='utf8')
print('PASS: eight raw REFR/XTele fields, reciprocal pairs, and rebased expected transforms')
for x in out: print(x['source_cell'],'->',x['destination_cell'],[round(z,3) for z in x['expected_pawn_center_cm']], round(x['expected_yaw_degrees'],3))
