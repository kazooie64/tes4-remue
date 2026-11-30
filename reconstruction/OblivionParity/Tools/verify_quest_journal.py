"""Compare two packed Unreal branches to independent journal observations from actual retail saves."""
import argparse
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[5]
RETAIL = ROOT/'scenarios/gameplay-rules/retail-runner/runs/20261125T0055066004542Z-world-live/se38-saved-state.json'
EXPECTED = 'e83e550737dfea898f0cc5c4f601d847c91cda8b74f246eb3420449b8ba4efed'
parser = argparse.ArgumentParser()
parser.add_argument('verification', type=Path)
parser.add_argument('out', type=Path)
args = parser.parse_args()
raw = RETAIL.read_bytes()
if hashlib.sha256(raw).hexdigest() != EXPECTED:
    raise SystemExit('The retail receipt changed; reconcile before scoring.')
retail = json.loads(raw)
rows=[]
for run in ('run-1','run-2'):
    for phase, labels in [('write',('slot1','slot2')), ('read',('loaded1','loaded2'))]:
        path = args.verification/run/(phase+'.json')
        observed = json.loads(path.read_bytes())['samples']
        for branch,label in zip(('direct','via'),labels):
            retail_branch=retail['branches'][branch]
            quest=retail_branch['quest']
            expected = {key: next(x['done'] for x in quest['stages'] if x['index']==n)
                        for key,n in [('done190',190),('done200',200)]}
            expected.update(complete=quest['complete'], journal=[e['localization']['english_remaster'] for e in quest['dated_entries']])
            got = {key:observed[label][key] for key in expected}
            rows.append(dict(run=run,phase=phase,branch=branch,retail_slot_sha256=retail_branch['slot']['sha256'],
                             candidate_sha256=hashlib.sha256(path.read_bytes()).hexdigest(),expected=expected,observed=got,passed=expected==got))
result={'retail_evidence_sha256':EXPECTED,'comparisons':rows,'passed':len(rows)==8 and all(r['passed'] for r in rows),
        'scope':'Exact English journal list, saved completion flag and bits for the two terminal branches. No post-repeat retail save.'}
args.out.write_text(json.dumps(result,indent=2),encoding='utf-8')
print(f"{sum(r['passed'] for r in rows)}/{len(rows)} branch comparisons passed")
raise SystemExit(0 if result['passed'] else 1)

