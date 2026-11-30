"""Replay the recorded input and readback windows continuously in the packaged pawn."""
import argparse
import json
import math
from pathlib import Path
import subprocess
import sys
import tempfile
from verify_playable import ROOT, SOURCE, read, sha

sys.path.insert(0, str(ROOT/'scenarios/gameplay-rules/collision-real'))
import compare_trace as sealed


def sealed_protocol():
    durations, points = sealed.reference()
    receipt = ROOT/'games/oblivion-19115871/agents/input-controls/work/release-investigation/journal-timing.json'
    calls = read(receipt)['calls']
    intervals = []
    for n, ms in enumerate(durations, 1):
        before = calls[f'close_{n}']['return_to_press_wall_s']
        after = calls[f'open_{n}']['release_estimate_to_request_wall_s']
        intervals.extend([{'phase': 'before', 'seconds': before}, {'phase': 'held', 'seconds': ms/1000},
                          {'phase': 'after', 'seconds': after}])
    return intervals, durations, points, {'clock_receipt': sha(receipt), 'endpoint_reference': sealed.DIGEST}


def live_protocol():
    run = ROOT/'scenarios/gameplay-rules/retail-runner/runs/20261125T0351585111936Z-retail-startup-test/configured-profile'
    # Transcribed independently from the baseline and three later console images.
    positions = [(-26.22,525.75,-211.28),(-30.17,390.44,-211.28),
                 (-62.59,34.84,-197.02),(-68.43,34.84,-197.02)]
    frame_shas = ['d0af596781b4a8f1b4635f85dfe2e266e50780ca0f8414172faf7e88b6e277e1',
                  '010e121e009dbae0567d9b538d1ebc676fde3ee5e51ec8d9e5e916fd23e7694e',
                  '7299cb671fc9df27c97f1cebdae4318195b1fc8bd1dfc75acbe5c61ff6bfb12e',
                  'cab61c5485b69523a833d5327e341d8d149a08c329e293a844e1c3610994b275']
    edge_shas = ['9f4b792f1b6f22508316a7ff2dfc00c35ef1d0858eccecf6c41b18c59bdc937e',
                 '92807a458227a5abaeeadc26ae415a038bd17a7500fd133621e19d784f185cfa',
                 'd3406d43f333b9f181ac6b34d703e86886dcf730a387634479da46efcb0309b6']
    intervals, durations = [], []
    for n, digest in enumerate(frame_shas):
        stem = 'posed-origin-after-stationary' if n==0 else f'exact-route-h{n}-endpoint'
        sidecar = read(run/(stem+'.frame.json'))
        if sha(run/(stem+'.png')) != digest or sidecar['sha256'] != digest or sidecar['pid'] != 23436:
            raise ValueError(f'Invalid live observation {stem}')
        if n==0:
            continue
        path = run/f'exact-route-h{n}.edges.json'
        info = read(path)
        if sha(path) != edge_shas[n-1] or not info['input_complete'] or info['pid'] != sidecar['pid']:
            raise ValueError(f'Invalid live input {n}')
        edges = {e['event']:(e['before_ns']+e['after_ns'])*0.5e-9 for e in info['events']}
        held = edges['w_up']-edges['w_down']
        delay = edges['console_down']-edges['w_up']
        durations.append(held*1000)
        intervals.extend([{'phase':'before','seconds':0.9 if n==1 else 0.},
                          {'phase':'held','seconds':held}, {'phase':'after','seconds':delay}])
    points = [[x*1.42875,-y*1.42875,z*1.42875] for x,y,z in positions]
    return intervals,durations,points,{'capture_frames':frame_shas, 'clock_receipts':edge_shas,
        'protocol':'November 25 UTC at measured QPC midpoint durations, after 600 ms release. Engine input-consumption frames are unobserved. Idle time between later holds is omitted after stopped observations.'}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('package', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--helper', type=float)
    parser.add_argument('--gait', choices=('run', 'walk', 'sprint'), default='run')
    parser.add_argument('--hz', type=int, default=120)
    parser.add_argument('--duration-braking', action='store_true', help='Isolate gait-duration braking with zero speed-proportional drag')
    parser.add_argument('--reference', choices=('sealed','live600'), default='sealed')
    args = parser.parse_args()
    if args.helper is not None and (not math.isfinite(args.helper) or args.helper <= 0):
        parser.error('helper must be finite and positive')
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    exe = (args.package/'OblivionParity/Binaries/Win64/OblivionParity.exe').resolve(strict=True)
    if args.reference == 'live600':
        intervals, durations, retail, hashes = live_protocol()
    else:
        intervals, durations, retail, hashes = sealed_protocol()
    timeline = output/'input.json'
    timeline.write_text(json.dumps({'hz': args.hz, 'intervals': intervals}, indent=2), encoding='utf-8')
    with tempfile.TemporaryDirectory(prefix='parity-input-timeline-') as tmp:
        argv = [str(exe), '-nullrhi', '-nosound', '-unattended', '-NoSplash', '-NoSteam', f'-UserDir={tmp}',
                f'-AbsLog={output}/timeline.log', '-ParityScenario=route-timeline',
                f'-ParityTimeline={timeline}', f'-ParityReport={output}/timeline.json']
        if args.helper is not None:
            argv.extend([f'-ParityGroundGait={args.gait}', f'-ParityHelperCmS={args.helper}'])
        if args.duration_braking:
            argv.append('-ParityDurationBraking')
        subprocess.run(argv, timeout=180, check=True, creationflags=subprocess.CREATE_NO_WINDOW)
    trace = read(output/'timeline.json')
    if args.duration_braking and (trace.get('separate_braking') is not True or trace.get('braking_friction') != 0):
        raise ValueError('Candidate did not apply the requested braking model')
    if trace['mode'] != 'route-timeline' or trace['dropped_events']:
        raise ValueError('Incomplete trace')
    frames = trace['frames']
    coordinates = lambda f: [f[k] for k in ('x','y','z')]
    starts = [coordinates(f) for f in frames if f['edge']=='baseline']
    ends = [coordinates(f) for f in frames if f['edge']=='readback']
    if len(starts)!=1 or len(ends)!=3:
        raise ValueError('Incomplete observation boundaries')
    cutoffs = [f for f in frames if f['edge'] in ('end','readback')]
    if len(cutoffs)!=len(intervals):
        raise ValueError('Missing an interval')
    for actual, wanted in zip(cutoffs, intervals, strict=True):
        if actual['interval']!=wanted['phase'] or abs(actual['interval_elapsed']-wanted['seconds'])>1.e-6:
            raise ValueError(f"Clock mismatch in {actual['interval']}: {actual['interval_elapsed']} vs {wanted['seconds']}")
    axes=[(1,0,0),(-0.9995752563102516,-0.02914287172354425,0)]
    comparisons=[]
    points=starts+ends
    for n, ms in enumerate(durations):
        diff=[(b-a)-(rb-ra) for a,b,ra,rb in zip(points[n],points[n+1],retail[n],retail[n+1])]
        signed=[sum(x*u for x,u in zip(diff,axis))/(ms/1000) for axis in axes]
        early=math.dist(points[n],retail[n]); late=math.dist(points[n+1],retail[n+1])
        limit=.1/(ms/1000)
        comparisons.append({'hold':n+1,'start_error_cm':early,'endpoint_error_cm':late,
                            'signed_speed_errors_cm_s':signed,'speed_tolerance_cm_s':limit,
                            'signed_speed_passes':[abs(v)<=limit for v in signed],
                            'passed':early<=.1 and late<=.1 and all(abs(v)<=limit for v in signed)})
    summary={'scope':hashes.get('protocol','Tests the hypothesis that recorded pre-input and post-release wall intervals were all active game time. Retail engine frames were not recorded.'),
             'references':hashes,'exe_sha256':sha(exe),'input_sha256':sha(timeline),
             'trace_sha256':sha(output/'timeline.json'),'hz':args.hz,'helper_input':args.helper,
             'max_speed_observed':trace['max_speed_cm_s'],'separate_braking':trace.get('separate_braking'),
             'braking_friction':trace.get('braking_friction'),'holds':comparisons}
    (output/'summary.json').write_text(json.dumps(summary,indent=2),encoding='utf-8')
    print([(r['hold'],round(r['endpoint_error_cm'],4),r['passed']) for r in comparisons])
    return 0 if all(r['passed'] for r in comparisons) else 1


if __name__ == '__main__':
    raise SystemExit(main())
