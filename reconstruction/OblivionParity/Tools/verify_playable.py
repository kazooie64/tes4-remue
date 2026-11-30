"""Exercise the packaged scenes, render the HUD, and compare the actual three-hold controller trace."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import subprocess
import tempfile

PROJECT = Path(__file__).resolve().parents[1]
ROOT = PROJECT.parents[3]
SOURCE = ROOT / 'scenarios/gameplay-rules/retail-runner/runs/20261124T0505452859966Z-live'
RAW = SOURCE / 'route-readbacks.json'

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def read(path):
    return json.loads(path.read_bytes())

def run(exe, phase, output, profile, helper_cm_s=None, gait=None, duration_braking=False):
    if (helper_cm_s is None) != (gait is None):
        raise ValueError('helper speed and gait must be supplied together')
    if helper_cm_s is not None and (not math.isfinite(helper_cm_s) or helper_cm_s <= 0 or gait not in ('walk', 'run', 'sprint')):
        raise ValueError('expected a positive finite helper speed and walk, run or sprint gait')
    report = output / (phase + '.json')
    flags = ['-RenderOffscreen', '-windowed', '-ResX=1100', '-ResY=700', '-d3d11'] if phase == 'visual' else ['-nullrhi']
    args = [str(exe), *flags, '-unattended', '-nosound', '-NoSplash', '-NoSteam',
            f'-UserDir={profile}', f'-AbsLog={output / (phase + ".log")}',
            f'-ParityScenario={phase}', f'-ParityReport={report}']
    if phase in ('route', 'route-response') and helper_cm_s is not None:
        args.extend([f'-ParityHelperCmS={helper_cm_s!r}', f'-ParityGroundGait={gait}'])
    if duration_braking and phase in ('route', 'route-response'):
        args.append('-ParityDurationBraking')
    proc = subprocess.run(args, cwd=exe.parent, timeout=120, creationflags=subprocess.CREATE_NO_WINDOW)
    if proc.returncode != 0 or not report.is_file():
        raise RuntimeError(f'{phase}: exit {proc.returncode}; see {output / (phase + ".log")}')
    result = read(report)
    if duration_braking and phase in ('route', 'route-response') and (result.get('separate_braking') is not True or result.get('braking_friction') != 0):
        raise ValueError('Candidate did not apply the requested braking model')
    if phase in ('route', 'route-response') and helper_cm_s is not None:
        actual = result.get('max_speed_cm_s')
        if not isinstance(actual, (int, float)) or abs(actual - helper_cm_s) > max(1e-4, helper_cm_s * 1e-6):
            raise ValueError(f'{phase}: requested helper was not reflected in observed max speed: {actual}')
    return result

def verify_museum(write, loaded):
    w = write['samples']
    required = ('travel','start_quest','picked_all','donated_all','save1','death_event','save2')
    clean = lambda s:{k:v for k,v in s.items() if k != 'selected_slot'}
    return {
        'production_interactions': all(write[k] is True for k in required) and write['donate_empty'] is False,
        'incomplete_at_eleven': w['eleven']['placed'] == 11 and not w['eleven']['complete'],
        'twelve_donations': w['found']['placed'] == w['found']['contributions'] == 12 and not w['found']['inventory'],
        'found_outcome': (w['found']['stage'],w['found']['done190'],w['found']['done200']) == (200,False,True),
        'una_outcome': (w['dead']['stage'],w['dead']['done190'],w['dead']['done200']) == (200,True,True),
        'una_dead': any(n['ref']=='Oblivion.esm:01586E' and n['dead'] for n in w['dead']['npcs']),
        'fresh_process_restore': loaded['load1'] and loaded['load2'] and all(clean(w[k])==clean(loaded['samples'][k]) for k in ('found','dead')),
    }

def compare_route(result):
    retail = read(RAW)
    frames = result['frames']
    axes=[(1,0,0),(-0.9995752563102516,-0.02914287172354425,0)]
    def cm(pos):
        return [1.42875*pos[0],-1.42875*pos[1],1.42875*pos[2]]
    baseline = cm(retail['baseline']['xyz_tes'])
    comparisons = []
    for sample in retail['holds']:
        num = sample['hold']
        if sha(SOURCE / sample['readback_png']) != sample['frame_sha256']:
            raise ValueError('retail frame hash mismatch')
        group = [row for row in frames if row['hold'] == num]
        start = next(row for row in group if row['edge'] == 'start')
        end = next(row for row in group if row['edge'] == 'release')
        pos = lambda r: [r[k] for k in ('x','y','z')]
        observed = cm(sample['xyz_tes'])
        signed = [sum(((e-b)-(r-s))*a for e,b,r,s,a in zip(pos(end),pos(start),observed,baseline,axis)) for axis in axes]
        seconds=sample['requested_hold_ms']/1000
        start_error=math.dist(pos(start),baseline)
        error=math.dist(pos(end),observed)
        comparisons.append(dict(hold=num,frames=len(group)-2,actual_seconds=end['elapsed'],nominal_seconds=seconds,
            start_error_cm=start_error,endpoint_error_cm=error,signed_lateral_speed_error_cm_s=[x/seconds for x in signed],
            speed_tolerance_cm_s=0.1/seconds,passed=max([start_error,error]+[abs(x) for x in signed])<=0.1))
        baseline=observed
    return comparisons

def verify_atlas(data):
    expected = read(PROJECT / 'Content/ParityData/Atlas/route-expectations.json')['routes']
    observed = {p['ref']:p for p in data['portals']}
    results=[]
    for exp in expected:
        fact=observed[exp['source_ref']]
        error = math.dist(fact['xyz'],exp['expected_pawn_center_cm'])
        yaw_error = abs((fact['yaw']-exp['expected_yaw_degrees']+180)%360-180)
        ok = fact['entered'] and fact['found'] and fact['used'] and fact['aimed_ref']==exp['source_ref']
        ok = ok and fact['after']=='Atlas:'+exp['destination_cell'] and fact['before']=='Atlas:'+exp['source_cell']
        results.append(dict(ref=fact['ref'],cm_error=error,yaw_error=yaw_error,passed=ok and error<=0.1 and yaw_error<=0.01))
    return results

def verify_visual(data, output):
    from PIL import Image, ImageStat
    stats={}
    for name in ('house','menu','museum'):
        img=Image.open(output/(name+'.png')).convert('RGB')
        stats[name]={'dimensions':list(img.size),'rgb_stddev':ImageStat.Stat(img).stddev,'sha256':sha(output/(name+'.png'))}
    pages=[f['page'] for f in data['frames']]
    return {'rhi':data['rhi'],'scene_stats':stats,'input_pages':pages,
            'passed': pages==[0,1,0] and data['rhi'] not in ('None','Null') and
            all(max(x['rgb_stddev'])>5 for x in stats.values()) and len(set(x['sha256'] for x in stats.values()))==3}

def main():
    p=argparse.ArgumentParser()
    p.add_argument('package',type=Path);p.add_argument('out',type=Path)
    p.add_argument('--phases',nargs='+',choices=('museum','visual','route','portals'),default=['museum','portals','route','visual'])
    p.add_argument('--helper-cm-s',type=float,help='Conditional route speed helper; requires --gait')
    p.add_argument('--gait',choices=('walk','run','sprint'),help='Conditional route gait; requires --helper-cm-s')
    args=p.parse_args()
    if (args.helper_cm_s is None) != (args.gait is None) or (args.helper_cm_s is not None and (not math.isfinite(args.helper_cm_s) or args.helper_cm_s <= 0)):
        p.error('--helper-cm-s must be positive and finite and supplied together with --gait')
    output=args.out.resolve(); output.mkdir(parents=True,exist_ok=False)
    exe=(args.package/'OblivionParity/Binaries/Win64/OblivionParity.exe').resolve()
    summary={'exe_sha256':sha(exe),'retail_route_sha256':sha(RAW),'errors':[]}
    with tempfile.TemporaryDirectory(prefix='parity-playable-') as workspace:
        for phase in args.phases:
            try:
                data=run(exe,phase,output,Path(workspace)/phase,args.helper_cm_s,args.gait)
                if phase=='museum':
                    loaded=run(exe,'museumload',output,Path(workspace)/phase)
                    summary[phase]=verify_museum(data,loaded)
                if phase=='portals': summary[phase]=verify_atlas(data)
                if phase=='route':
                    summary[phase]=compare_route(data)
                    if args.helper_cm_s is not None:
                        summary['route_parameters']={'helper_cm_s':args.helper_cm_s,'gait':args.gait,'observed_max_speed_cm_s':data['max_speed_cm_s'],'scope':'conditional diagnostic; retail helper and gait not established'}
                if phase=='visual': summary[phase]=verify_visual(data,output)
            except (OSError, ValueError, KeyError, RuntimeError, subprocess.SubprocessError, StopIteration) as ex:
                summary['errors'].append(f'{phase}: {ex}')
    (output/'summary.json').write_text(json.dumps(summary,indent=2),encoding='utf-8')
    print(json.dumps(summary,indent=2))
    if summary['errors']: return 2
    checks=[*summary.get('museum',{}).values(), *(x['passed'] for k in ['route','portals'] for x in summary.get(k,[]))]
    if 'visual' in summary: checks.append(summary['visual']['passed'])
    return 0 if checks and all(checks) else 1
if __name__=='__main__': raise SystemExit(main())

