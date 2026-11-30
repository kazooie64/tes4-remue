"""Pack archived Adrian GLB render placements as UE-world triangles; no collision implied."""
import json, struct, pathlib, numpy as np
base=pathlib.Path(r'C:\Dev\game-parity\games\oblivion-19115871\first-interior\content')
out=pathlib.Path(__file__).resolve().parents[1]/'Content/ParityData/world-adrian-render.bin'
d=json.loads((base/'cell.json').read_text())
vertices=[]; indices=[]; count=0; roles={}
cache={}
def read_glb(path):
    raw=path.read_bytes(); jl=struct.unpack_from('<I',raw,12)[0]; j=json.loads(raw[20:20+jl]); off=20+jl; bl=struct.unpack_from('<I',raw,off)[0]; binary=raw[off+8:off+8+bl]
    def acc(i):
        a=j['accessors'][i]; b=j['bufferViews'][a['bufferView']]; dtype={5126:'<f4',5125:'<u4',5123:'<u2',5121:'u1'}[a['componentType']]; n={'SCALAR':1,'VEC3':3}[a['type']]; start=b.get('byteOffset',0)+a.get('byteOffset',0); stride=b.get('byteStride',np.dtype(dtype).itemsize*n)
        return np.ndarray((a['count'],n),dtype=dtype,buffer=binary,offset=start,strides=(stride,np.dtype(dtype).itemsize)).copy()
    parts = []
    def walk(node_index, parent):
        node = j['nodes'][node_index]
        if any(key in node for key in ('translation', 'rotation', 'scale')):
            raise ValueError(f'Unmapped node transform in {path}')
        matrix = parent @ np.asarray(node.get('matrix', np.eye(4).ravel()), dtype='f8').reshape(4,4,order='F')
        if 'mesh' in node:
            for p in j['meshes'][node['mesh']]['primitives']:
                if p.get('mode',4) == 4:
                    normal = acc(p['attributes']['NORMAL']) if 'NORMAL' in p['attributes'] else None
                    parts.append((acc(p['attributes']['POSITION']), normal, acc(p['indices']).reshape(-1), matrix))
        for child in node.get('children', []):
            walk(child, matrix)
    for index in j['scenes'][j.get('scene',0)]['nodes']:
        walk(index, np.eye(4))
    return parts
for v in d['visuals']:
    if v['role'] not in ('architecture','furniture'): continue
    path=base/v['mesh']
    if not path.exists(): continue
    if str(path) not in cache: cache[str(path)]=read_glb(path)
    m=np.array(v['matrix'],dtype='f8').reshape((4,4),order='F')
    for xyz,normal,tri,node in cache[str(path)]:
        transform = m @ node
        world=np.column_stack((xyz,np.ones(len(xyz))))@transform.T
        ue=world[:,[0,2,1]]*100
        if normal is None:
            normal=np.zeros_like(xyz)
            a,b,c=tri.reshape(-1,3).T
            face=np.cross(xyz[b]-xyz[a],xyz[c]-xyz[a])
            for corners in (a,b,c): np.add.at(normal,corners,face)
        normal=(normal @ np.linalg.pinv(transform[:3,:3]))[:,[0,2,1]]
        normal/=np.maximum(np.linalg.norm(normal,axis=1,keepdims=True),1e-12)
        if np.linalg.det(transform[:3,:3])<0: tri=tri.reshape(-1,3)[:,[0,2,1]].ravel()
        indices.append(tri.astype('<u4')+count)
        vertices.append(np.column_stack((ue,normal)).astype('<f4'))
        count+=len(xyz)
    roles[v['role']]=roles.get(v['role'],0)+1
vv=np.concatenate(vertices); ii=np.concatenate(indices)
out.write_bytes(struct.pack('<4sII',b'PWR2',len(vv),len(ii))+vv.tobytes()+ii.astype('<u4').tobytes())
print(json.dumps({'file':str(out),'vertices':len(vv),'triangles':len(ii)//3,'instances':roles,'bytes':out.stat().st_size}))
