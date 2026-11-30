"""Run isolated release evidence suites into one new directory, including open collision gates."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from verify_playable import run

tools=Path(__file__).resolve().parent
project=tools.parent
p=argparse.ArgumentParser()
p.add_argument('package',type=Path); p.add_argument('output',type=Path)
a=p.parse_args()
package=a.package.resolve(); output=a.output.resolve()
output.mkdir(parents=True,exist_ok=False)
sha=lambda path:hashlib.sha256(path.read_bytes()).hexdigest()
game=package/'OblivionParity/Binaries/Win64/OblivionParity.exe'
initial=sha(game)
suites={
    'offline':['offline_appcontainer.py',str(package),'--output',str(output/'offline')],
    'doors':['verify_walkthrough.py',str(package),'--output',str(output/'doors')],
    'objects':['verify_world_state.py',str(package),str(output/'objects')],
    'landscape':['verify_landscape_run.py',str(package),str(output/'landscape')],
    'scenarios':['verify_playable.py',str(package),str(output/'scenarios')],
    'pak':['verify_staged_data.py',str(package),str(output/'pak.json')],
    'census':['verify_packaged_census.py',str(package),str(output/'census')],
}
def execute(job):
    name,argv=job
    with (output/(name+'-runner.log')).open('wb') as stream:
        r=subprocess.run([sys.executable,'-B',str(tools/argv[0]),*argv[1:]],cwd=project,stdout=stream,stderr=subprocess.STDOUT,
                         timeout=600,creationflags=subprocess.CREATE_NO_WINDOW)
    return name,r.returncode
with ThreadPoolExecutor(max_workers=3) as executor: codes=dict(executor.map(execute,suites.items()))
if codes['offline']==0:
    key,code=execute(('journals',['verify_quest_journal.py',str(output/'offline'),str(output/'journals.json')]))
    codes[key]=code
launch=output/'standalone'; launch.mkdir()
with tempfile.TemporaryDirectory(prefix='parity-distribution-launch-') as t:
    visual=run(package/'OblivionParity.exe','visual',launch,Path(t)/'profile')
pages=[f['page'] for f in visual['frames']]
standalone={'launcher_sha256':sha(package/'OblivionParity.exe'),'game_sha256':sha(game),'renderer':visual['rhi'],
            'pages':pages,'passed':visual['rhi']=='D3D11' and pages==[0,1,0]}
(launch/'summary.json').write_text(json.dumps(standalone,indent=2),encoding='utf-8')
scene=json.loads((output/'scenarios/summary.json').read_bytes())
open_holds=[s['hold'] for s in scene['route'] if not s['passed']]
healthy=not scene['errors'] and scene['visual']['passed'] and all(scene['museum'].values()) and len(scene['portals'])==8 and all(p['passed'] for p in scene['portals'])
accepted=initial==sha(game) and all(v==0 for k,v in codes.items() if k!='scenarios') and standalone['passed'] and healthy and codes['scenarios']==int(bool(open_holds))
result={'package_sha256':initial,'suites_exit_codes':codes,'standalone':standalone,'all_listed_controls_passed_except_open_collision':accepted,
        'collision_holds_open':open_holds,'world_acceptance_sha256':sha(tools/'WORLD-ACCEPTANCE.md')}
(output/'suites.json').write_text(json.dumps(result,indent=2),encoding='utf-8')
print(json.dumps(result,indent=2));raise SystemExit(0 if accepted else 1)

