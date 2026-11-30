"""Predeclare and replay Sol's 30 Hz retail protocol without reading its endpoints."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile
from verify_playable import sha


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('package', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    exe = (args.package/'OblivionParity/Binaries/Win64/OblivionParity.exe').resolve(strict=True)
    holds = (12,60,36)
    intervals = []
    for n,ticks in enumerate(holds):
        intervals.extend([dict(phase='before',seconds=1 if n==0 else 0),dict(phase='held',seconds=ticks/30),
                          dict(phase='after',seconds=18/30)])
    spec = out/'input.json'
    spec.write_text(json.dumps(dict(hz=30,intervals=intervals),indent=2),encoding='utf-8')
    with tempfile.TemporaryDirectory(prefix='tes4-fixed-tick-') as tmp:
        subprocess.run([str(exe),'-nullrhi','-nosound','-unattended','-NoSteam',f'-UserDir={tmp}',
                        '-ParityScenario=route-timeline',f'-ParityReport={out}/trace.json',
                        f'-ParityTimeline={spec}',f'-ParityCollisionExport={out}/geometry.json',
                        f'-AbsLog={out}/engine.log'],cwd=exe.parent,timeout=180,check=True,creationflags=subprocess.CREATE_NO_WINDOW)
    raw = json.loads((out/'trace.json').read_bytes())
    assert raw['dropped_events']==0 and raw['mode']=='route-timeline'
    points = []
    for n,num in enumerate(holds,1):
        for phase, selected in [('held',(1,num)),('after',(1,4,18))]:
            fs=[row for row in raw['frames'] if row['edge']=='frame' and row['interval']==phase and row['hold']==n]
            assert len(fs)==(num if phase=='held' else 18),(n,phase,len(fs))
            for i,row in enumerate(fs,1):
                assert abs(row['interval_elapsed']-i/30)<1.e-6 and row['movement_events']
                if i in selected:
                    points.append(dict(hold=n,phase=phase,tick=i,xyz_ue_cm=[row[k] for k in 'xyz'],
                                       speed_cm_s=row['speed']))
    result = dict(status='candidate prediction awaiting independent fixed-tick retail capture',
                  engine_sha256=sha(exe),input_sha256=sha(spec),trace_sha256=sha(out/'trace.json'),
                  edge_ticks=[0,12,30,90,108,144,162],measured=points)
    (out/'prediction.json').write_text(json.dumps(result,indent=2)+'\n',encoding='utf-8')
    print([(r['hold'],r['xyz_ue_cm']) for r in points if r['phase']=='after' and r['tick']==18])


if __name__=='__main__':
    main()
