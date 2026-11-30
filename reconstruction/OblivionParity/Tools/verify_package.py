#!/usr/bin/env python3
"""Run a relocated packaged game twice with isolated profiles; compare observations.

Usage: python Tools/verify_package.py <packaged Windows directory> --output <new directory>
Exit 0 only for complete acceptance, 1 for a failed check, 2 for harness errors.
No retail process, retail saves, or original package files are changed.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[5]
REF = ROOT / 'games/oblivion-19115871/first-interior/reference/retail-20261113-195729'
QUEST = ROOT / 'scenarios/gameplay-rules/retail-runner/runs/20261124T0505452859966Z-live'
PINS = {
    REF / 'capture-56816af717cca70af06dd6875c620595357918ee2aa950f856363adf598c8761.json': '56816af717cca70af06dd6875c620595357918ee2aa950f856363adf598c8761',
    REF / '07-initial-console.png': '4dc5e90bb70ea46a8a52bc65bfc411af68bc278d5bc5554342b814c8875e4fdc',
    REF / '19-target-aligned.png': '3e3decb3883cf64521bf869a8c599344c8e38ed8d451d1af5a2961d28daecbc5',
    REF / '25-recheck-inventory.png': 'e30f0e8c7709035ed34e9890df52412f30bd3be59566f4f3b28ee2ef9d767a88',
    REF / '38-after-slot-reload.png': '178cc2d1ed37658de6792d53f45b7858589970eb0c6ee61e2518e667442f7c78',
    QUEST / 'quest-readbacks.json': '939d24b5db3b905641390d6824f5a7a96e9f694097c8a0a06949b89c7870fdc2',
    QUEST / 'quest-direct-200.png': 'b9f1af384a146bef6995e609fb55a9307a0226f16dfc5ce510c9d3ba7f3dcecb',
    QUEST / 'quest-via-190.png': '48eb865907b1d505e5fd3ebbfd27a1e4a392b3d7dbf0369cbc2206a83215fd59',
    QUEST / 'quest-via-after-reload.png': 'cae0c435a86eea8690ce19ad6f1dc1cc2fc6707833a6b7343b940cf26447e8f9',
}

def digest(path):
    h = hashlib.sha256()
    with path.open('rb') as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b''):
            h.update(chunk)
    return h.hexdigest()

def inventory(directory):
    return {p.relative_to(directory).as_posix(): digest(p) for p in sorted(directory.rglob('*')) if p.is_file()}

def check_pin():
    errors = []
    for path, wanted in PINS.items():
        if not path.is_file(): errors.append(f'missing reference: {path}')
        elif digest(path) != wanted: errors.append(f'reference digest mismatch: {path}')
    return errors

def launch(exe, phase, userdir, output, timeout):
    report = output / f'{phase}.json'
    args = [str(exe), '-nullrhi', '-unattended', '-nosound', '-nopause',
            f'-UserDir={userdir}', f'-ParityScenario={phase}', f'-ParityReport={report}']
    start = time.monotonic()
    with (output / f'{phase}.stdout.txt').open('wb') as out, (output / f'{phase}.stderr.txt').open('wb') as err:
        process = subprocess.Popen(args, cwd=exe.parent, stdout=out, stderr=err,
                                   creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        try:
            code = process.wait(timeout=timeout)
            timed_out = False
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
            code, timed_out = None, True
    result = {'args': args, 'pid': process.pid, 'elapsed_seconds': round(time.monotonic()-start, 3), 'exit_code': code, 'timed_out': timed_out}
    if report.is_file():
        result['receipt_sha256'] = digest(report)
        result['receipt'] = json.loads(report.read_text(encoding='utf-8-sig'))
    return result

MENU_REPORT_FLAGS = {
    'write': (
        'empty_slot_rejected', 'empty_slot_state_unchanged',
        'left_right_ignored_on_menu', 'left_right_ignored_on_save_slots',
        'left_right_ignored_on_load_slots', 'left_right_ignored_on_level_up',
        'unrelated_page_choices_leave_game_state_unchanged',
        'load_confirmation_opened', 'load_no_keeps_current_state',
        'load_escape_returns_to_list', 'load_yes_restores_slot1',
    ),
    'slotread': ('slot1_load_confirmed', 'slot1_restored', 'slot2_load_confirmed', 'slot2_restored'),
}

def menu_report_errors(receipt, require_fields=True):
    """Fail closed for current menu receipts; explicitly allow old schema-1 receipts when requested."""
    if not isinstance(receipt, dict) or type(receipt.get('schema')) is not int or receipt['schema'] != 1:
        return ['expected a schema-1 menu report']
    phase = receipt.get('phase')
    required = MENU_REPORT_FLAGS.get(phase)
    if required is None:
        return [f'unsupported menu report phase: {phase!r}']
    if not require_fields and not any(key in receipt for key in required):
        return []
    return [f'{phase}.{key} must be true (got {receipt.get(key)!r})'
            for key in required if receipt.get(key) is not True]

def run(package, output, timeout):
    output.mkdir(parents=True, exist_ok=False)
    result = {'schema': 1, 'retail_build': 'steam:19115871', 'reference_hashes': {str(k.relative_to(ROOT)): v for k,v in PINS.items()}, 'errors': [], 'runs': []}
    result['errors'].extend(check_pin())
    if result['errors']:
        return result
    original = inventory(package)
    if not original: raise ValueError('package directory is empty')
    result['package_files'] = original
    with tempfile.TemporaryDirectory(prefix='oblivion-parity-relocated-') as temp:
        temp = Path(temp)
        relocated = temp / 'relocated' / 'Windows'
        shutil.copytree(package, relocated)
        if inventory(relocated) != original: raise ValueError('relocated copy differs from original package')
        candidates = list(relocated.glob('**/Binaries/Win64/OblivionParity-Win64-Shipping.exe')) + list(relocated.glob('**/Binaries/Win64/OblivionParity.exe'))
        if len(candidates) != 1: raise ValueError(f'expected exactly one packaged game executable, found {candidates}')
        exe = candidates[0]
        result['executable'] = exe.relative_to(relocated).as_posix()
        for index in (1, 2):
            run_out = output / f'run-{index}'
            run_out.mkdir()
            userdir = temp / f'isolated-user-{index}'
            userdir.mkdir()
            entry = {'index': index, 'userdir': str(userdir), 'userdir_initially_empty': not any(userdir.iterdir())}
            entry['write'] = launch(exe, 'write', userdir, run_out, timeout)
            entry['files_after_write'] = inventory(userdir)
            for relative, wanted in entry['files_after_write'].items():
                if relative.lower().endswith('.sav'):
                    archived = run_out / 'saves' / relative
                    archived.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copyfile(userdir / relative, archived)
                    if digest(archived) != wanted: raise ValueError(f'save archive mismatch: {relative}')
            entry['slotread'] = launch(exe, 'slotread', userdir, run_out, timeout)
            entry['files_after_slotread'] = inventory(userdir)
            entry['read'] = launch(exe, 'read', userdir, run_out, timeout)
            entry['files_after_read'] = inventory(userdir)
            result['runs'].append(entry)
    return result

def validate(result):
    checks = result['checks'] = []
    def check(name, passed, detail):
        checks.append({'name': name, 'passed': bool(passed), 'detail': detail})
        if not passed: result['errors'].append(name + ': ' + str(detail))
    if result['errors']: return
    stable = ('cell', 'level', 'inventory', 'stage', 'done190', 'done200',
              'complete', 'journal', 'npcs', 'attributes')
    for entry in result['runs']:
        prefix = f"run {entry['index']}"
        receipts = {}
        for phase in ('write', 'slotread', 'read'):
            process = entry[phase]
            receipt = process.get('receipt', {})
            check(f'{prefix} {phase} process', process['exit_code'] == 0 and not process['timed_out'], process)
            check(f'{prefix} {phase} receipt', receipt.get('schema') == 1 and receipt.get('phase') == phase, receipt)
            try:
                isolated = Path(receipt['save_dir']).resolve().is_relative_to(Path(entry['userdir']).resolve())
            except (KeyError, ValueError): isolated = False
            check(f'{prefix} {phase} isolated save directory', isolated, receipt.get('save_dir'))
            receipts[phase] = receipt
        w, sr, r = receipts['write'], receipts['slotread'], receipts['read']
        check(f'{prefix} independent write/slotread/read processes', len({entry['write']['pid'],entry['slotread']['pid'],entry['read']['pid']}) == 3,
              [entry['write']['pid'],entry['slotread']['pid'],entry['read']['pid']])
        for flag in MENU_REPORT_FLAGS['write']:
            check(f'{prefix} write {flag}', w.get(flag) is True, w.get(flag))
        for flag in MENU_REPORT_FLAGS['slotread']:
            check(f'{prefix} slotread {flag}', sr.get(flag) is True, sr.get(flag))
        for flag in ('empty_slot1', 'empty_slot2', 'placed_reference', 'activated', 'save_success',
                     'door_found', 'exit_door', 'return_found', 'return_door', 'pickup_second_start',
                     'travel_control', 'approach_apple', 'apple_pickup', 'save2_success'):
            check(f'{prefix} {flag}', w.get(flag) is True, w.get(flag))
        for flag in ('duplicate_stage_changed',):
            check(f'{prefix} {flag}', w.get(flag) is False, w.get(flag))
        for flag in ('load_success', 'load2_success'):
            check(f'{prefix} {flag}', r.get(flag) is True, r.get(flag))
        for flag in ('invalid_load', 'reloaded_duplicate_changed'):
            check(f'{prefix} {flag}', r.get(flag) is False, r.get(flag))
        for key, wanted in [('cell_id','0002C1C1'), ('item_base_id','00033668'), ('item_ref_id','0003EFE7'), ('initial_count',1), ('post_pickup_count',2)]:
            check(f'{prefix} retail {key}', w.get(key) == wanted, {'actual': w.get(key), 'expected': wanted})
        check(f'{prefix} retail reload count and cell', r.get('loaded_count') == 2 and r.get('cell_id') == '0002C1C1', {'count':r.get('loaded_count'), 'cell':r.get('cell_id')})
        check(f'{prefix} aim prompts', not w.get('off_target_prompt') and 'Cheese Wedge' in w.get('on_target_prompt','') and 'Steal' in w.get('on_target_prompt',''), {'off':w.get('off_target_prompt'), 'on':w.get('on_target_prompt')})
        check(f'{prefix} scene geometry', w.get('visual_triangles',0) > 0 and w.get('collision_components',0) > 0, {'visual_triangles':w.get('visual_triangles'), 'collision_components':w.get('collision_components')})
        ws, rs = w.get('samples',{}), r.get('samples',{})
        for sample, expected in [('slot1',(200,False,True)), ('slot2',(200,True,True))]:
            actual = ws.get(sample,{})
            got = (actual.get('stage'),actual.get('done190'),actual.get('done200'))
            check(f'{prefix} retail quest {sample}', got == expected, {'actual':got,'expected':expected})
        for before, after, a, b in [('slot1','loaded1',ws,rs),('slot2','loaded2',ws,rs),('slot2','cancelled',ws,ws),('loaded2','failedLoad',rs,rs),('loaded2','repeat',rs,rs)]:
            x,y = a.get(before,{}),b.get(after,{})
            mismatches = {key: [x.get(key),y.get(key)] for key in stable if key not in x or key not in y or x.get(key) != y.get(key)}
            # Position is restored independently of the simulation tick; allow sub-millimetre float serialization error.
            xp,yp = x.get('xyz'),y.get('xyz')
            if not (isinstance(xp,list) and isinstance(yp,list) and len(xp)==len(yp)==3 and all(isinstance(v,(int,float)) for v in xp+yp) and all(abs(i-j)<0.01 for i,j in zip(xp,yp))):
                mismatches['xyz'] = [xp,yp]
            check(f'{prefix} {before} -> {after}', not mismatches, mismatches)
        saves = {k:v for k,v in entry['files_after_write'].items() if k.lower().endswith('.sav')}
        check(f'{prefix} two separate save files', len(saves) >= 2 and len(set(saves.values())) >= 2, saves)
        check(f'{prefix} slotread leaves save files unchanged', all(entry['files_after_slotread'].get(k)==v for k,v in saves.items()), saves)
        check(f'{prefix} save files unchanged by read', all(entry['files_after_read'].get(k)==v for k,v in saves.items()), saves)
    if len(result['runs']) == 2:
        for phase in ('write','read'):
            a,b = [e[phase].get('receipt',{}) for e in result['runs']]
            for key in ('initial_count','post_pickup_count','loaded_count','item_ref_id','cell_id'):
                if key in a or key in b:
                    check(f'repeat {phase} {key}', a.get(key)==b.get(key), [a.get(key),b.get(key)])

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('package', type=Path, nargs='?')
    p.add_argument('--output', type=Path)
    p.add_argument('--check-report', type=Path, help='validate a current write or slotread JSON report without launching a package')
    p.add_argument('--allow-legacy-menu-report', action='store_true', help='allow a schema-1 report predating the menu controls')
    p.add_argument('--timeout', type=float, default=120)
    a = p.parse_args()
    try:
        if a.check_report:
            report_path = a.check_report.resolve(strict=True)
            receipt = json.loads(report_path.read_text(encoding='utf-8-sig'))
            errors = menu_report_errors(receipt, require_fields=not a.allow_legacy_menu_report)
            print(json.dumps({'report': str(report_path), 'errors': errors, 'passed': not errors}, indent=2))
            return 0 if not errors else 1
        if a.package is None or a.output is None:
            p.error('package and --output are required unless --check-report is used')
        package, output = a.package.resolve(strict=True), a.output.resolve()
        if not package.is_dir() or output == package or package in output.parents:
            raise ValueError('package must be a directory and output must be outside it')
        if a.timeout <= 0: raise ValueError('timeout must be positive')
        result = run(package, output, a.timeout)
        # Acceptance checks are performed by validate() below.
        validate(result)
        (output / 'verification.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
        print(json.dumps({'output': str(output), 'errors': result['errors'], 'passed': not result['errors']}, indent=2))
        return 1 if result['errors'] else 0
    except Exception as exc:
        print(f'verification error: {type(exc).__name__}: {exc}', file=sys.stderr)
        return 2

if __name__ == '__main__':
    sys.exit(main())
