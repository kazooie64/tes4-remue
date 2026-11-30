"""Independent prefix-sum and seam checks against archived LAND payloads."""
import hashlib,json,struct,sys
from pathlib import Path
PROJECT=Path(__file__).resolve().parents[1]
ROOT=Path(r'C:/Dev/reverse-games/oblivion-research/19115871')
sys.path.insert(0,str(ROOT/'legacy/tools'))
from records import decoded_payload,subfields
data=PROJECT/'Content/ParityData'; receipt=json.loads((data/'tamriel-land-receipt.json').read_text())
b=(data/'tamriel-land.ptl').read_bytes(); assert hashlib.sha256(b).hexdigest()==receipt['sha256']
magic,count=struct.unpack_from('<4sI',b); assert magic==b'PTL1' and count==len(receipt['records']) and len(b)==8+count*1101
tiles={}; points=[]
for i in range(count):
    at=8+1101*i; x,y,base=struct.unpack_from('<iif',b,at); delta=struct.unpack_from('<1089b',b,at+12)
    def val(col,row): return (base+sum(delta[r*33] for r in range(row+1))+sum(delta[row*33+1:row*33+col+1]))*8
    # Different formulation from the runtime recurrence: two independent prefix sums.
    tiles[x,y]=[val(col,row) for row in range(33) for col in range(33)]
selected=[(17,25),(16,25),(18,25),(17,24),(17,26),(0,0),(-10,10),(30,-10)]
index={(r['x'],r['y']):r for r in receipt['records']}
snap=ROOT/'snapshot/OblivionRemastered/Content/Dev/ObvData/Data'
install=Path(json.loads((ROOT/'state/snapshot-manifest.json').read_text())['source'])/'OblivionRemastered/Content/Dev/ObvData/Data'
for xy in selected:
    if xy not in index: continue
    r=index[xy]; path=snap/r['plugin'] if (snap/r['plugin']).is_file() else install/r['plugin']
    with path.open('rb') as f:
        f.seek(r['offset']); tag,size,flags,form,_=struct.unpack('<4sIIII',f.read(20)); assert tag==b'LAND'
        raw=decoded_payload(f.read(size),0,size,flags)
    values=[raw[o:o+n] for _,name,o,n in subfields(raw) if name=='VHGT']; assert len(values)==1
    raw=values[0]; assert hashlib.sha256(raw).hexdigest()==r['vhgt_sha256']
    offset=struct.unpack_from('<f',raw)[0]; d=struct.unpack_from('<1089b',raw,4)
    for col,row in ((0,0),(17,6),(32,0),(0,32),(32,32),(13,19)):
        z=(offset+sum(d[j*33] for j in range(row+1))+sum(d[row*33+1:row*33+col+1]))*8
        assert z==tiles[xy][row*33+col]
        points.append({'cell':list(xy),'vertex':[col,row],'height_tes':z,'form':r['form']})
seams=[];counts={'east_vertex_pairs':0,'north_vertex_pairs':0,'mismatch_pairs':0,'max_difference_tes':0}
for (x,y),a in tiles.items():
    for direction,neighbor,side in [('east',(x+1,y),'east'),('north',(x,y+1),'north')]:
        if neighbor not in tiles: continue
        other=tiles[neighbor]
        for i in range(33):
            first=a[i*33+32] if side=='east' else a[32*33+i]
            second=other[i*33] if side=='east' else other[i]
            k=direction+'_vertex_pairs'; counts[k]+=1
            diff=abs(first-second)
            if diff>0.0001:
                counts['mismatch_pairs']+=1;counts['max_difference_tes']=max(counts['max_difference_tes'],diff)
                if len(seams)<100: seams.append({'cell':[x,y],'direction':direction,'vertex':i,'a':first,'b':second})
assert len(points)>=30 and all(xy in tiles for xy in [(17,25),(16,25),(18,25),(17,24),(17,26)])
result={'method':'Direct winning-record VHGT raw payload hash and independent 2-prefix-sum sampled vertices; all available adjacent exported edge pairs compared',
        'tile_count':count,'sampled_vertices':points,'seam_counts':counts,'first_mismatches':seams,
        'limit':'Compares source LAND to itself, not remaster runtime terrain, collision, texture or nav parity.'}
out=data/'tamriel-land-verification.json';out.write_text(json.dumps(result,indent=2),encoding='utf-8')
print('PASS',count,'tiles,',len(points),'raw-heldout vertices;',counts)
