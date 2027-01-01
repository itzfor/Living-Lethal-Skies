# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""pack_model.py <in.npz from make_dish.py> <big.npz from make_big.py> <out.bin> <seven yard.npz from make_yard.py, objects 64-70> <tank.npz from make_tank.py>: the file for the game (loadModels, gs_hw_models.inl).
'LSM1', version 5, pieces, levels, corners, indices; for the small and the big dish: middle and radius, axis and depth, side; per piece and level first
index, indices, first corner, 0; corners: place 3 floats, normal and openness 4 signed bytes, colour and material 4 bytes; indices;
number of yards, points per side of their shadows; per yard: dish's foot on the map 3 floats, height of the land above it, its shadows'
first corner x, z and side; then per yard two bytes a point: sun kept off, closed in. Pieces 0-17: the small dish; 18-37: the big one; 38-44: the yards; 45-53: the guard tank."""
import struct,sys
import numpy as np
d,big=np.load(sys.argv[1]),np.load(sys.argv[2]); yards=[np.load(p) for p in sys.argv[4:11]]; tank=np.load(sys.argv[11]); assert len(yards)==7
parts=[]; vs=[]; ix=[]; nv=ni=0
for k in range(47+len(yards)):
    src,name=(d,k) if k<18 else (big,k-18) if k<38 else (yards[k-38],18) if k<45 else (tank,k-45)
    for l in range(3):
        if f'{name}_{l}_v' not in src: parts.append((ni,0,nv,0)); continue
        v,i=src[f'{name}_{l}_v'],src[f'{name}_{l}_i']; o=np.zeros(len(v),[('p','<f4',3),('n','i1',4),('c','u1',4)])
        n=v[:,3:6]/np.maximum(np.linalg.norm(v[:,3:6],axis=1,keepdims=True),1e-6)
        o['p']=v[:,:3]; o['n'][:,:3]=np.round(n*127); o['n'][:,3]=np.round(np.clip(v[:,10],0,1)*127); o['c'][:,:3]=np.round(np.clip(v[:,6:9],0,1)*255); o['c'][:,3]=np.round(v[:,9]*85)
        parts.append((ni,len(i),nv,0)); vs.append(o); ix.append(i.astype('<u4')); nv+=len(v); ni+=len(i)
with open(sys.argv[3],'wb') as f:
    f.write(b'LSM1'+struct.pack('<5I',5,47+len(yards),3,nv,ni)+b''.join(np.array([*q['mid'],q['rim'],*q['ax'],q['deep'],*q['side'],0],'<f4').tobytes() for q in (d,big))+np.array(parts,'<u4').tobytes())
    for o in vs: f.write(o.tobytes())
    for i in ix: f.write(i.tobytes())
    f.write(struct.pack('<2I',len(yards),len(yards[0]['shade'])))
    for y in yards: s=y['site']; f.write(np.array([s[0],s[1],s[2],s[3],*y['shadeat']],'<f4').tobytes())
    for y in yards: f.write(y['shade'].tobytes())
print(nv,'corners',ni//3,'triangles',len(yards),'yards')
