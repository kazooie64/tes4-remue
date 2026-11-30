#!/usr/bin/env python3
"""Independent packaged walk/door and three-process progression verifier.

Runs a relocated package without desktop windows. Native output is compared to
raw, pinned plugin XTEL bytes, and support/movement are checked from traces.
"""
import argparse, importlib, json, math, os, pathlib, shutil, struct, subprocess, sys, tempfile, time
from PIL import Image, ImageStat
import verify_package as base
ROOT=base.ROOT
PROJECT=pathlib.Path(__file__).resolve().parents[1]
RESEARCH=pathlib.Path(r'C:\Dev\reverse-games\oblivion-research\19115871')
ATLAS=PROJECT/'Content/ParityData/Atlas/world-atlas.json'
ATLAS_SHA='8a1cc7d05ea2db59013ff5516242c800913c2912f926e8c4bc25b1c1680a33aa'
PLUGIN_SHA='1771d044249ccf20577711a0d5692dce785812a761cb46d0ac345224af2060ca'
PAIRS=[
 ('anvil','Oblivion.esm:035DB0','Oblivion.esm:00967D','Oblivion.esm:035DB6','Oblivion.esm:0308D3',13755042,22955621),
 ('bruma','Oblivion.esm:003AAF','Oblivion.esm:00505C','Oblivion.esm:00517B','Oblivion.esm:0302ED',14302509,22766805),
]

def raw_expectations():
    if base.digest(ATLAS)!=ATLAS_SHA: raise ValueError('world-atlas hash differs from pre-build pinned copy')
    sys.path.insert(0,str(RESEARCH/'legacy/tools'))
    from records import decoded_payload, origin, subfields
    from common import DATA_REL
    root=pathlib.Path(json.loads((RESEARCH/'state/source-inventory.json').read_text())['root'])
    plugin=root/DATA_REL/'AltarESPMain.esp'
    if base.digest(plugin)!=PLUGIN_SHA: raise ValueError('installed plugin differs from archived build hash')
    atlas=json.loads(ATLAS.read_text(encoding='utf-8-sig')); portals=atlas['portals']
    byref={p['ref']:p for p in portals}; origins={}
    def ue(v): return [v[0]*1.42875,-v[1]*1.42875,v[2]*1.42875]
    for p in portals:
        if p['cell'] not in origins:
            q=ue(p['source']);origins[p['cell']]=[q[0],q[1],q[2]-110]
    for p in portals:
        if p['destination_cell'] not in origins:
            q=ue(p['arrival']);origins[p['destination_cell']]=[q[0],q[1],q[2]-96]
    output={}
    with plugin.open('rb') as f:
        tag,n,flags,raw,_=struct.unpack('<4sIIII',f.read(20)); payload=decoded_payload(f.read(n),0,n,flags)
        masters=[payload[p:p+k].rstrip(b'\0').decode('cp1252') for _,t,p,k in subfields(payload) if t=='MAST']+['AltarESPMain.esp']
        for name,cell,out,back,dest,off1,off2 in PAIRS:
            for ref,other,src,dst,offset in [(out,back,cell,dest,off1),(back,out,dest,cell,off2)]:
                f.seek(offset); tag,n,flags,raw,_=struct.unpack('<4sIIII',f.read(20))
                if tag!=b'REFR': raise ValueError(f'{ref} offset is not a REFR')
                payload=decoded_payload(f.read(n),0,n,flags); fields={t:payload[p:p+k] for _,t,p,k in subfields(payload)}
                actual=origin(raw,masters); target=origin(struct.unpack_from('<I',fields['XTEL'])[0],masters)
                arrival=struct.unpack('<6f',fields['XTEL'][4:28]); source=struct.unpack('<6f',fields['DATA'][:24]); p=byref[ref]
                if actual!=ref or target!=other or p['cell']!=src or p['destination_cell']!=dst or list(source)!=p['source'] or list(arrival)!=p['arrival']:
                    raise ValueError(f'raw plugin/atlas disagreement for {ref}')
                pos=ue(arrival); origin_cm=origins[dst]; center=[pos[0]-origin_cm[0],pos[1]-origin_cm[1],pos[2]-origin_cm[2]+90]
                output[ref]={'offset':offset,'source_cell':src,'destination_cell':dst,'destination_ref':target,'raw_arrival':list(arrival),'expected_xyz':center,'expected_yaw':math.degrees(arrival[5])-90}
    return {'plugin':str(plugin),'plugin_sha256':PLUGIN_SHA,'atlas_sha256':ATLAS_SHA,'method':'raw REFR XTEL and DATA reread, 1.42875 cm per TES unit, Y flipped, atlas cell rebase, 90 cm pawn offset','doors':output}

def process(exe,phase,out,profile,extra,graphical):
    report=out/(phase+'.json'); flags=['-RenderOffscreen','-windowed','-ResX=1100','-ResY=700','-d3d11'] if graphical else ['-nullrhi']
    args=[str(exe),*flags,'-unattended','-nosound','-NoSplash','-NoSteam',f'-UserDir={profile}',f'-AbsLog={out/(phase+".log")}',f'-ParityScenario={phase}',f'-ParityReport={report}',*extra]
    start=time.monotonic()
    with (out/(phase+'.stdout')).open('wb') as stdout,(out/(phase+'.stderr')).open('wb') as stderr:
        p=subprocess.Popen(args,cwd=exe.parent,stdout=stdout,stderr=stderr,creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
        try: code=p.wait(timeout=120); timeout=False
        except subprocess.TimeoutExpired: p.kill();p.wait();code=None;timeout=True
    r={'args':args,'pid':p.pid,'exit_code':code,'timed_out':timeout,'elapsed_seconds':round(time.monotonic()-start,3)}
    if report.is_file(): r['report_sha256']=base.digest(report);r['receipt']=json.loads(report.read_text(encoding='utf-8-sig'))
    return r

def walk_checks(result,expect,source,outref,backref,dest,folder):
    checks={}; r=result.get('receipt',{}); rows=r.get('frames',[])
    checks['process_exit']=result['exit_code']==0 and not result['timed_out']
    checks['d3d11']=r.get('rhi','').lower() in ('d3d11','direct3d11')
    for leg,ref,fromcell,tocell in [(0,outref,source,dest),(1,backref,dest,source)]:
        subset=[x for x in rows if x.get('leg')==leg]
        def one(edge):
            matches=[x for x in subset if x.get('edge')==edge]
            return matches[0] if len(matches)==1 else {}
        start=one('settled'); before=one('before_use');after=one('after_use'); walking=[x for x in subset if x.get('edge')=='walking']
        def xy(row):return [row.get('x',float('nan')),row.get('y',float('nan'))]
        distances=[d for row in walking+[before] if start and row for d in [math.dist(xy(start),xy(row))] if math.isfinite(d)]
        moved=max(distances,default=0)
        exp=expect['doors'][ref];xyz=after.get('immediate_arrival_xyz',[]);yaw=after.get('immediate_arrival_yaw')
        try: delta=math.dist(xyz,exp['expected_xyz']); yaw_delta=abs((yaw-exp['expected_yaw']+180)%360-180)
        except (TypeError,ValueError): delta=yaw_delta=None
        if delta is not None and not (math.isfinite(delta) and math.isfinite(yaw_delta)): delta=yaw_delta=None
        checks[f'leg{leg}']={'complete_trace':bool(start and before and after and walking),
            'source_and_target':start.get('cell')=='Atlas:'+fromcell and before.get('cell')=='Atlas:'+fromcell and before.get('aimed_ref')==ref,
            'authored_support':start.get('authored_floor') is True and before.get('authored_floor') is True and any(x.get('authored_floor') is True for x in walking),
            'independent_horizontal_distance_cm':moved,'walked_25cm':moved>=25,
            'correct_transition':after.get('cell')=='Atlas:'+tocell and after.get('activated_ref')==ref,
            'immediate_arrival_error_cm':delta,'immediate_yaw_error_degrees':yaw_delta,'raw_xtel_match':delta is not None and delta<=0.1 and yaw_delta<=0.01}
    screenshots={}
    for name in ('outbound','inbound'):
        path=folder/(name+'.png')
        if path.is_file():
            try:
                im=Image.open(path).convert('RGB');screenshots[name]={'sha256':base.digest(path),'dimensions':im.size,'rgb_stddev':ImageStat.Stat(im).stddev}
            except OSError: pass
    checks['rendered_frames']=len(screenshots)==2 and all(max(s['rgb_stddev'])>5 for s in screenshots.values())
    checks['screenshots']=screenshots
    return checks

def validate_progression(processes,errors):
    observations=[r.get('receipt',{}).get('observations',{}) for r in processes]
    if not all(observations):
        errors.append('progression: raw observations missing; scenario booleans alone are insufficient')
        return {'present':False}
    w,r,z=observations
    try:
        before=w['before_save1'];loaded=r['after_load1'];draft=r['before_confirm'];after=r['after_confirm'];saved=r['before_save2'];restored=z['after_load2']
        checks={
            'pending_initial_and_reload':before['level']==loaded['level']==1 and before['pending'] is True and loaded['pending'] is True and before['attributes']==loaded['attributes'],
            'draft_point_exhaustion':draft['available_points']==0 and draft['allocated'].get('Strength')==5 and draft['allocated'].get('Intelligence')==3 and draft['allocated'].get('Luck')==1,
            'level_and_attributes':after['level']==2 and after['pending'] is False and all(after['attributes'].get(k)==v for k,v in {'Strength':60,'Intelligence':43,'Luck':51}.items()),
            'cross_process_restore':all(saved[k]==restored[k] for k in ('level','pending','attributes','available_points','allocated','rest_open')),
            'independent_slots':before['slot']==1 and loaded['slot']==1 and saved['slot']==2 and restored['slot']==2,
        }
        errors.extend('progression: '+k for k,v in checks.items() if not v)
        return checks
    except (KeyError,TypeError) as ex:
        errors.append(f'progression: incomplete raw observations: {ex}')
        return {'present':False}

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('package',type=pathlib.Path);p.add_argument('--output',required=True,type=pathlib.Path);a=p.parse_args()
    output=a.output.resolve();package=a.package.resolve(strict=True)
    if not package.is_dir() or output==package or package in output.parents: raise ValueError('invalid package/output')
    output.mkdir(parents=True,exist_ok=False); summary={'errors':[],'walks':{},'progression':{}}
    try:
        summary['reference']=raw_expectations();summary['package_files']=base.inventory(package)
        with tempfile.TemporaryDirectory(prefix='oblivion-walkthrough-') as tmp:
            temp=pathlib.Path(tmp);copy=temp/'relocated/Windows';shutil.copytree(package,copy)
            if base.inventory(copy)!=summary['package_files']: raise ValueError('copy hash mismatch')
            exe=copy/'OblivionParity/Binaries/Win64/OblivionParity.exe'
            if not exe.is_file():raise ValueError('packaged executable missing')
            summary['exe_sha256']=base.digest(exe)
            for name,cell,out,back,dest,_,_ in PAIRS:
                folder=output/name;folder.mkdir();profile=temp/(name+'-profile');profile.mkdir()
                r=process(exe,'walkdoors',folder,profile,[f'-FromCell={cell}',f'-ViaDoor={out}',f'-ReturnDoor={back}'],True)
                checks=walk_checks(r,summary['reference'],cell,out,back,dest,folder)
                summary['walks'][name]={'process':r,'checks':checks}
                for key in ('process_exit','d3d11','rendered_frames'):
                    if not checks[key]:summary['errors'].append(f'{name}: {key}')
                for leg in ('leg0','leg1'):
                    for key in ('complete_trace','source_and_target','authored_support','walked_25cm','correct_transition','raw_xtel_match'):
                        if not checks[leg][key]: summary['errors'].append(f'{name}: {leg} {key}')
            folder=output/'progression';folder.mkdir();profile=temp/'progress-profile';profile.mkdir();ps=[]
            for phase in ('progresswrite','progressread','progressverify'):
                r=process(exe,phase,folder,profile,[],False);ps.append(r)
                if r['exit_code']!=0 or r['timed_out'] or r.get('receipt',{}).get('phase')!=phase or r.get('receipt',{}).get('pass') is not True: summary['errors'].append(f'progression: {phase} failed')
                saves={k:v for k,v in base.inventory(profile).items() if k.lower().endswith('.sav')}
                r['save_hashes']=saves
                for rel,h in saves.items():
                    dest=folder/phase/rel;dest.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(profile/rel,dest)
                    if base.digest(dest)!=h: raise ValueError('progression archive mismatch')
            summary['progression']['processes']=ps
            if len(set(r['pid'] for r in ps))!=3:summary['errors'].append('progression PIDs not independent')
            slot1='Saved/SaveGames/OblivionParitySlot1.sav';slot2='Saved/SaveGames/OblivionParitySlot2.sav'
            hashes=[p['save_hashes'] for p in ps]
            if not (hashes[0].get(slot1) and hashes[1].get(slot1)==hashes[0][slot1] and hashes[2].get(slot1)==hashes[0][slot1] and hashes[1].get(slot2) and hashes[2].get(slot2)==hashes[1][slot2] and hashes[1][slot2]!=hashes[1][slot1]):
                summary['errors'].append('progression: missing, changed, or identical save files')
            # Validate raw state separately from scenario booleans when available.
            summary['progression']['raw_observations']=validate_progression(ps,summary['errors'])
    except Exception as e:summary['errors'].append(f'{type(e).__name__}: {e}')
    (output/'summary.json').write_text(json.dumps(summary,indent=2,allow_nan=False)+'\n',encoding='utf-8')
    print(json.dumps({'output':str(output),'errors':summary['errors']},indent=2));return 1 if summary['errors'] else 0

if __name__=='__main__':sys.exit(main())
