"""Launch the game, read back its submitted world sections, and verify each reference."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from verify_playable import run

p=argparse.ArgumentParser();p.add_argument('package',type=Path);p.add_argument('output',type=Path)
args=p.parse_args()
out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
exe=(args.package/'OblivionParity/Binaries/Win64/OblivionParity.exe').resolve()
with tempfile.TemporaryDirectory(prefix='parity-runtime-census-') as t:
    actual=run(exe,'census',out,Path(t)/'isolated')
cmd=[sys.executable,'-B',str(Path(__file__).with_name('verify_runtime_census.py')),str(out/'census.json')]
process=subprocess.run(cmd,capture_output=True,text=True,timeout=180)
(out/'validator.stderr').write_text(process.stderr,encoding='utf-8')
result=json.loads(process.stdout)
result['exe_sha256']=hashlib.sha256(exe.read_bytes()).hexdigest()
result['reference_count']=sum(len(c['refs']) for c in actual['cells'])
floor_sections={s['file']:s for c in actual['cells'] for s in c['sections'] if s['section']==0 and s['indices'] and s['file'] in ('anvil-lighthouse.bin','anvil-ulfgar.bin')}
result['authored_diffuse_bindings']={name:s['diffuse_texture'] for name,s in floor_sections.items()}
if len(floor_sections)!=2 or any('MID_M_ArchiveDiffuse' not in s['material'] or s['diffuse_texture']!='/Game/ParityMaterials/T_InteriorFloorStone01.T_InteriorFloorStone01' for s in floor_sections.values()):
    result['errors'].append('Packaged floor material or source diffuse missing')
    result['pass']=False
(out/'summary.json').write_text(json.dumps(result,indent=2),encoding='utf-8')
print(json.dumps(result));raise SystemExit(0 if result['pass'] and process.returncode==0 else 1)

