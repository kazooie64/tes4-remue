"""Verify the packaged binary and release evidence, including the open collision outcomes."""
import hashlib
import json
import argparse
from pathlib import Path

project=Path(__file__).resolve().parents[1]
game=project.parent
root=project.parents[3]
receipts=game/'verification-runs'
cli=argparse.ArgumentParser()
cli.add_argument('--release',type=Path,default=receipts/'release-20261124-final')
cli.add_argument('--build-log',type=Path,default=game/'package-release-final.log')
args=cli.parse_args()
release=args.release.resolve()
def sha(path): return hashlib.sha256(path.read_bytes()).hexdigest()
def load(path): return json.loads(path.read_bytes())
def require(condition, message):
    if not condition: raise ValueError(message)

package=game/'Packaged/Windows'
runtime=package/'OblivionParity/Binaries/Win64/OblivionParity.exe'
digest=sha(runtime)
paths={
 'windows_build':args.build_log.resolve(),
 'standalone':release/'standalone/summary.json',
 'offline':release/'offline/verification.json',
 'doors':release/'doors/summary.json',
 'objects':release/'objects/summary.json',
 'landscape':release/'landscape/summary.json',
 'scenarios':release/'scenarios/summary.json',
 'journals':release/'journals.json',
 'pak':release/'pak.json',
 'suites':release/'suites.json',
 'runtime_census':release/'census/summary.json',
 'runtime_meshes':release/'census/census.json',
 'world_matrix':project/'Tools/WORLD-ACCEPTANCE.md',
 'sources':project/'Content/ParityData/Atlas/asset-audit.json',
 'coverage':project/'Content/ParityData/Atlas/placement-coverage.json',
 'terrain_source':project/'Content/ParityData/tamriel-land-verification.json',
 'material_import':game/'material-import.json',
 'retail_handback':root/'scenarios/gameplay-rules/retail-runner/runs/20261125T0055066004542Z-world-live/save-restoration-independent.json',
}
offline=load(paths['offline']);doors=load(paths['doors']);objects=load(paths['objects'])
terrain=load(paths['landscape']);scenarios=load(paths['scenarios']);launch=load(paths['standalone'])
census=load(paths['runtime_census']);suites=load(paths['suites'])
require(census['pass'] and not census['errors'] and census['exe_sha256']==digest,'runtime per-reference census')
require(len(census['counts'])==4 and census['reference_count']==512,'four census interiors')
require(len(census['authored_diffuse_bindings'])==2,'two Anvil floor texture bindings')
require(suites['all_listed_controls_passed_except_open_collision'] and suites['package_sha256']==digest,'release suites')
require(suites['world_acceptance_sha256']==sha(paths['world_matrix']),'world criteria changed')
require('BUILD SUCCESSFUL' in paths['windows_build'].read_text(encoding='utf-8-sig',errors='replace') or
        'BUILD SUCCESSFUL' in paths['windows_build'].read_text(encoding='utf-16',errors='replace'),'build log')
require(not offline['errors'] and all(x['passed'] for x in offline['checks']),'offline regressions')
require(offline['package_files']==doors['package_files'],'verifiers ran different packages')
for name,hash_ in offline['package_files'].items(): require(sha(package/name)==hash_,f'packaged file changed: {name}')
require(all(h==digest for h in (offline['package_files'][offline['executable']],doors['exe_sha256'],objects['exe_sha256'],
                                terrain['exe_sha256'],scenarios['exe_sha256'],launch['game_sha256'])),'executable mismatch')
require(launch['passed'] and not doors['errors'] and all(doors['progression']['raw_observations'].values()),'launcher or walkthrough')
require(set(doors['walks'])=={'anvil','bruma'},'walked interior pairs')
for town,walk in doors['walks'].items():
    for leg in ('leg0','leg1'):
        checks=walk['checks'][leg]
        require(all(checks[k] for k in ('authored_support','walked_25cm','correct_transition','raw_xtel_match')),f'{town} {leg}')
require(objects['passed'] and terrain['passed'] and not scenarios['errors'] and scenarios['visual']['passed'],'gameplay verification')
require(len(scenarios['portals'])==8 and all(p['passed'] for p in scenarios['portals']),'portal comparisons')
journal=load(paths['journals']); require(journal['passed'] and len(journal['comparisons'])==8,'journal observations')
pak=load(paths['pak']); require(pak['passed'] and pak['staged_count']==pak['source_count'],'source readback')
require(sha(package/'OblivionParity/Content/Paks/OblivionParity-Windows.pak')==pak['pak_sha256'],'PAK changed')
for f,file_sha in pak['files'].items():require(sha(project/'Content/ParityData'/f)==file_sha,f'source data changed: {f}')
handback=load(paths['retail_handback'])
require(handback['validated'] and len(handback['originals'])==8,'retail save restoration receipt')
report={
 'build':19115871,'engine':'5.9.0-60738873','package':package.relative_to(root).as_posix(),
 'game_exe_sha256':digest,'package_files':len(offline['package_files']),'verified_data_files':pak['staged_count'],
 'offline_checks':len(offline['checks']),'archived_portal_directions_verified':len(scenarios['portals']),
 'authored_interior_walks':list(doors['walks']),'real_save_journal_comparisons':len(journal['comparisons']),
 'world_reference_census':census['counts'],'placed_references_examined':census['reference_count'],
 'runtime_landscape_tiles':load(paths['terrain_source'])['tile_count'],'landscape_probes':len(terrain['visited_probe_cells']),
 'collision_holds':scenarios['route'],
 'milestone_decision':{
     'scope':'Steam 19115871. Existing milestone weights and representative cases.',
     'previous_points':26,
     'added':{'standalone_windows':5,'world_and_content_integration':12,'clean_offline_end_to_end':5},
     'earned':{'archive_recovery':20,'gameplay_rules':4,'implementation':18,'retail_comparison':6},
     'points_of_100':48,
 },
 'evidence':{key:{'path':p.relative_to(root).as_posix(),'sha256':sha(p)} for key,p in paths.items()},
}
(game/'verified-checkpoint.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
print(f"Verified {digest}: {report['package_files']} packaged files and {report['verified_data_files']} source-data files.")
print(f"Collision holds passing: {sum(row['passed'] for row in report['collision_holds'])}/3.")

