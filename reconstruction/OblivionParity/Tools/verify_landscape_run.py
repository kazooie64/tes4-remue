"""Check streaming, character support and physical ray heights against winning LAND fields in a game package."""
import argparse
import functools
import hashlib
import json
from pathlib import Path
import struct
import sys
import tempfile
from verify_playable import run

project=Path(__file__).resolve().parents[1]
root=project.parents[3]
archive=Path(json.loads((root/'games/oblivion-19115871/game.json').read_bytes())['input_root'])
sys.path.insert(0,str(archive/'legacy/tools'))
from records import decoded_payload, subfields

p=argparse.ArgumentParser()
p.add_argument('package',type=Path);p.add_argument('output',type=Path)
args=p.parse_args()
out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
exe=(args.package/'OblivionParity/Binaries/Win64/OblivionParity.exe').resolve()
receipt=json.loads((project/'Content/ParityData/tamriel-land-receipt.json').read_bytes())
tiles={(r['x'],r['y']):r for r in receipt['records']}
snapshot=archive/'snapshot/OblivionRemastered/Content/Dev/ObvData/Data'
install=Path(json.loads((archive/'state/snapshot-manifest.json').read_bytes())['source'])/'OblivionRemastered/Content/Dev/ObvData/Data'
@functools.cache
def raw_center(x,y):
    rec=tiles[x,y];path=snapshot/rec['plugin']
    if not path.is_file(): path=install/rec['plugin']
    with path.open('rb') as f:
        f.seek(rec['offset'])
        tag,size,flags,_,_=struct.unpack('<4sIIII',f.read(20))
        if tag!=b'LAND':raise ValueError('record mismatch')
        payload=decoded_payload(f.read(size),0,size,flags)
    (raw,)=[payload[o:o+n] for _,name,o,n in subfields(payload) if name=='VHGT']
    if hashlib.sha256(raw).hexdigest()!=rec['vhgt_sha256']: raise ValueError('payload hash mismatch')
    base,=struct.unpack_from('<f',raw);delta=struct.unpack_from('<1089b',raw,4)
    return 8*(base+sum(delta[i*33] for i in range(17))+sum(delta[16*33+1:16*33+17]))
with tempfile.TemporaryDirectory(prefix='terrain-qa-') as t:
    profile=Path(t)/'profile'
    walk,load=[run(exe,phase,out,profile) for phase in ('landwalk','landload')]
frames=walk['frames']+load['frames']
checks={}
checks['tile_count']=all(r.get('total_tiles')==len(tiles) and r.get('active_tiles')==9 for r in frames)
checks['began_on_land']=(walk['frames'][0].get('tile_x'),walk['frames'][0].get('tile_y'))==(17,25) and walk['frames'][0].get('terrain_support') is True
end=walk['frames'][-1]; restored=load['frames'][-1]
checks['walked_over_boundary']=end['edge']=='crossed_saved' and end.get('tile_x')==18 and end['x']>2673.2359 and end.get('terrain_support') is True
checks['fresh_process_restored']=restored.get('slot')==1 and restored.get('tile_x')==18 and restored.get('terrain_support') is True and abs(restored['x']-end['x'])<.1 and abs(restored['y']-end['y'])<.1
errors=[];unique=set()
for r in frames:
    for probe in r.get('vertex_probes',[]):
        coords=(probe['tile_x'],probe['tile_y']);unique.add(coords)
        height=raw_center(*coords)
        if probe['sample_height_tes']!=height or not probe['hit_terrain']:
            errors.append({'frame':r['frame'],'tile':coords,'sample_or_collision':probe})
        elif abs((height-7953.249)*1.42875-probe['hit_z_cm'])>.1:
            errors.append({'tile':coords,'height':height,'probe':probe})
checks['sampled_raw_heights']=len(unique)>=12 and not errors
report={'passed':all(checks.values()),'checks':checks,'visited_probe_cells':sorted(unique),'mismatch_count':len(errors),
        'first_mismatches':errors[:3],'exe_sha256':hashlib.sha256(exe.read_bytes()).hexdigest(),
        'start_tes_origin':[71856.96875,103224.2578125,7953.249],'tolerance_cm':.1}
(out/'summary.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
print(json.dumps(report))
raise SystemExit(0 if report['passed'] else 1)

