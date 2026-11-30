"""Measure the packaged pawn's key-up and braking response against the retail timing controls."""
import argparse
import math
from pathlib import Path
import tempfile
from verify_playable import SOURCE, read, run, sha
import json


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('package', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--helper-cm-s', type=float, help='Conditional speed helper; requires --gait')
    parser.add_argument('--gait', choices=('walk', 'run', 'sprint'), help='Conditional gait; requires --helper-cm-s')
    parser.add_argument('--duration-braking', action='store_true')
    args = parser.parse_args()
    if (args.helper_cm_s is None) != (args.gait is None) or (args.helper_cm_s is not None and (not math.isfinite(args.helper_cm_s) or args.helper_cm_s <= 0)):
        parser.error('--helper-cm-s must be positive and finite and supplied together with --gait')
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    exe = (args.package / 'OblivionParity/Binaries/Win64/OblivionParity.exe').resolve()
    reference = SOURCE / 'hold1-release-readbacks.json'
    retail = read(reference)
    with tempfile.TemporaryDirectory(prefix='parity-release-response-') as tmp:
        trace = run(exe, 'route-response', output, Path(tmp), args.helper_cm_s, args.gait, args.duration_braking)
    if trace['dropped_events'] or trace['mode'] != 'route-response':
        raise ValueError('Incomplete movement response trace')
    samples = {round(row['after_release_seconds'] * 1000): row for row in trace['frames']
               if row['edge'] in ('release', 'observation')}
    if set(samples) != {0, 120, 600}:
        raise ValueError('Missing an observation window')
    trials = []
    for trial in retail['trials']:
        ms = trial['requested_release_ms']
        row = samples[ms]
        if abs(row['elapsed'] - .40088) > 1.e-6 or abs(row['after_release_seconds'] - ms / 1000) > 1.e-6:
            raise ValueError('Incorrect simulated input or release duration')
        if sha(SOURCE / trial['readback_frame']) != trial['readback_sha256']:
            raise ValueError('Retail frame hash mismatch')
        expected = [v * scale for v, scale in zip(trial['xyz_tes'], (1.42875, -1.42875, 1.42875))]
        actual = [row[k] for k in ('x', 'y', 'z')]
        error = math.dist(actual, expected)
        trials.append({'trial': trial['label'], 'window_ms': ms, 'candidate_cm': actual,
                       'retail_cm': expected, 'error_cm': error, 'within_0_1_cm': error <= .1})
    report = {'executable_sha256': sha(exe), 'retail_sha256': sha(reference),
              'trace_sha256': sha(output / 'route-response.json'), 'trials': trials,
              'scope': 'Candidate uses active simulation time. Retail windows are host input intervals to the console request.'}
    if args.helper_cm_s is not None:
        report['parameters'] = {'helper_cm_s': args.helper_cm_s, 'gait': args.gait,
                                'observed_max_speed_cm_s': trace['max_speed_cm_s'],
                                'scope': 'conditional diagnostic; retail helper and gait not established'}
    (output / 'summary.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
    for trial in trials:
        print(f"{trial['trial']}: {trial['error_cm']:.6f} cm")


if __name__ == '__main__':
    main()
