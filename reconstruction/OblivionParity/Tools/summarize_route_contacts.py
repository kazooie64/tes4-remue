"""Locate the first actual blocking impact and step on the packaged three-hold route."""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path


def summarize(path):
    raw=path.read_bytes()
    trace=json.loads(raw)
    if trace['mode']!='route' or trace['dropped_events']!=0:
        raise ValueError('Expected the full continuous three-hold route')
    holds=[]
    for hold in (1,2,3):
        frames=[f for f in trace['frames'] if f['hold']==hold and f['edge']=='held']
        first={}
        counts=Counter()
        ticks=0
        for frame in frames:
            events=frame['movement_events']
            tick=[e for e in events if e['kind']=='tick']
            if len(tick)!=1 or tick[0]['frame']!=frame['engine_frame']:
                raise ValueError(f"Movement tick missing or misaligned at frame {frame['frame']}")
            ticks+=1
            for event in events:
                kind=event['kind']
                if kind not in ('impact','step'):
                    continue
                tags=event['hit']['component_tags']
                key='/'.join([kind,*tags])
                counts[key]+=1
                if key not in first:
                    first[key]={'t_seconds':frame['elapsed'],'hit_fraction':event['hit']['fraction'],
                                'impact_normal':event['hit']['impact_normal'],'support':event['floor']['hit']['component_tags']}
                    if kind=='step': first[key]['succeeded']=event['step_succeeded']
        holds.append({'hold':hold,'held_ticks':ticks,'first_contact_by_part':first,'event_counts':dict(counts)})
    return {'trace_sha256':hashlib.sha256(raw).hexdigest(),'radius_cm':trace['capsule_radius_cm'],
            'half_height_cm':trace['capsule_half_height_cm'],'step_height_cm':trace['step_height_cm'],
            'floor_angle_degrees':trace['walkable_floor_degrees'],'holds':holds,
            'scope':'Candidate UE component contacts. Retail actor/component identities were not captured in the pinned routes.'}


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('trace',type=Path)
    parser.add_argument('output',type=Path)
    args=parser.parse_args()
    with args.output.open('x',encoding='utf-8') as f:
        json.dump(summarize(args.trace),f,indent=2)
