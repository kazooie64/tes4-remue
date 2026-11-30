"""Run placed-reference persistence through two independent packaged game processes."""
import argparse
import hashlib
import json
from pathlib import Path
import tempfile
from verify_playable import run

parser=argparse.ArgumentParser()
parser.add_argument('package',type=Path)
parser.add_argument('output',type=Path)
args=parser.parse_args()
out=args.output.resolve()
out.mkdir(parents=True,exist_ok=False)
exe=(args.package/'OblivionParity/Binaries/Win64/OblivionParity.exe').resolve()
source=Path(__file__).resolve().parents[1]/'Content/ParityData/Atlas/placed-items.json'
cell=json.loads(source.read_bytes())['cells'][0]
refs={item['ref'] for item in cell['items']}
with tempfile.TemporaryDirectory(prefix='world-item-persistence-') as d:
    profile=Path(d)/'profile'
    write=run(exe,'worldwrite',out,profile)
    restore=run(exe,'worldread',out,profile)
s=write['samples']
saved=s['saved']; restored=restore['samples']['restored']
pose_errors=[abs(a-b) for a,b in zip(saved['xyz'],restored['xyz'],strict=True)]
taken=write.get('aimed_ref','')
expect=refs-{taken}
checks={
    'effective_owner': len(s['picked']['inventory'])==1 and s['picked']['inventory'][0]['owner']==cell['owner'],
    'correct_base_and_ref': taken in refs and s['picked']['inventory'][0]['ref']==taken and
        s['picked']['inventory'][0]['base']==next((i['base'] for i in cell['items'] if i['ref']==taken), None) if s['picked']['inventory'] else False,
    'same_base_references_exist_before': set(s['before']['targets'])>=refs and len(refs)==2,
    'used_reference': write.get('saw_item') is True and write.get('took_one') is True,
    'other_same_base_reference_preserved': (set(s['picked']['targets'])&refs)==expect,
    'different_cell': write['left'] and s['other']['cell']!=s['picked']['cell'],
    'reentry': write['returned'] and s['reentered']['cell']==s['before']['cell'] and (set(s['reentered']['targets'])&refs)==expect,
    'reboot': write['save'] and restore['load'] and {k:v for k,v in saved.items() if k!='xyz'}=={k:v for k,v in restored.items() if k!='xyz'},
    'exact_saved_coordinates': saved['state_xyz']==restored['state_xyz'],
    'live_pawn_pose': len(pose_errors)==3 and max(pose_errors)<0.01,
}
report={'checks':checks,'live_pawn_axis_errors_cm':pose_errors,'live_pawn_axis_tolerance_cm':0.01,'exe_sha256':hashlib.sha256(exe.read_bytes()).hexdigest(),
        'source_sha256':hashlib.sha256(source.read_bytes()).hexdigest(),'source_cell':cell['cell'],
        'refs':sorted(refs),'taken':taken,'passed':all(checks.values())}
(out/'summary.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
print(json.dumps(report,indent=2))
raise SystemExit(0 if report['passed'] else 1)

