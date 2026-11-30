"""Independent narrow parser for emitted UE5 tagged candidate saves, no game load."""
from pathlib import Path
import struct,json,hashlib
class Reader:
 def __init__(self,b):self.b=b;self.p=0
 def u32(self):v=struct.unpack_from('<I',self.b,self.p)[0];self.p+=4;return v
 def string(self):
  n=struct.unpack_from('<i',self.b,self.p)[0];self.p+=4
  assert -100000<n<100000
  if n==0:return ''
  if n>0:
   raw=self.b[self.p:self.p+n];self.p+=n
   assert len(raw)==n and raw[-1]==0
   return raw[:-1].decode('utf-8')
  char_count=-n;byte_count=char_count*2
  raw=self.b[self.p:self.p+byte_count];self.p+=byte_count
  assert len(raw)==byte_count and raw[-2:]==b'\0\0'
  return raw[:-2].decode('utf-16-le')
 def tree(self):
  name=self.string();count=self.u32();assert count<10
  return [name,[self.tree() for _ in range(count)]]
 def props(self):
  out={}
  while True:
   name=self.string()
   if name=='None':return out
   typ=self.tree();size=self.u32();flags=self.b[self.p];self.p+=1
   assert flags==0 or (flags==16 and typ[0]=='BoolProperty') or (flags==8 and typ[0]=='StructProperty' and typ[1][0][0] in ('Quat','Vector')),(name,flags)
   payload=self.b[self.p:self.p+size];assert len(payload)==size;self.p+=size
   r=Reader(payload);kind=typ[0];v={'type':typ,'bytes':size}
   if kind=='FloatProperty':v=struct.unpack('<f',payload)[0];assert size==4
   elif kind=='BoolProperty':v={'serialized_bool_flag':flags,'payload_bytes':size};assert size==0
   elif kind=='StrProperty':v=r.string();assert r.p==size
   elif kind=='IntProperty':v=r.u32();assert r.p==size
   elif kind=='StructProperty' and typ[1][0][0] in ('ParitySnapshot','Transform'):v=r.props();assert r.p==size
   elif kind=='StructProperty' and typ[1][0][0] in ('Quat','Vector'):
    n=4 if typ[1][0][0]=='Quat' else 3
    assert size==8*n
    v=list(struct.unpack('<'+'d'*n,payload))
   elif kind=='ArrayProperty':
    count=r.u32();assert count<10000
    if typ[1][0][0]=='StrProperty':v=[r.string() for _ in range(count)];assert r.p==size
    elif typ[1][0][0]=='StructProperty':v=[r.props() for _ in range(count)];assert r.p==size
   out[name]=v
def parse(p):
 b=p.read_bytes();assert b[:4]==b'GVAS'
 marker=struct.pack('<i',9)+b'Snapshot\0';assert b.count(marker)==1
 r=Reader(b);r.p=b.index(marker);out=r.props()
 assert r.p==len(b)-4 and b[-4:]==b'\0'*4
 return {'file':p.name,'bytes':len(b),'sha256':hashlib.sha256(b).hexdigest(),'properties':out}
if __name__=='__main__':
 here=Path(__file__).resolve().parent
 rows=[parse(p) for p in sorted(here.glob('slot*.sav'))]
 (here/'candidate-save-readback.json').write_text(json.dumps(rows,indent=2))
 for row in rows:print(row['file'],row['sha256'],json.dumps(row['properties']))
