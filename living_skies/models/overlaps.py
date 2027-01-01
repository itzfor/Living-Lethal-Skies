# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""overlaps.py <npz from make_dish.py / make_big.py> [pieces...]: faces lying in one another within 6 cm, looking the same way: they flicker.
Per level: how much, and the largest places (piece, material, height, box)."""
import sys,numpy as np
from collections import defaultdict
d=np.load(sys.argv[1]); P=[int(v) for v in sys.argv[2:]] or range(20)
def clip(a,b): # area of two triangles (2D) laid over each other
    poly=list(a)
    s=np.sign((b[1]-b[0])[0]*(b[2]-b[0])[1]-(b[1]-b[0])[1]*(b[2]-b[0])[0])
    for i in range(3):
        p,q=b[i],b[(i+1)%3]; e=q-p; out=[]
        side=[s*(e[0]*(v[1]-p[1])-e[1]*(v[0]-p[0])) for v in poly]
        for k in range(len(poly)):
            u,v,su,sv=poly[k],poly[(k+1)%len(poly)],side[k],side[(k+1)%len(poly)]
            if su>=0: out.append(u)
            if su*sv<0: out.append(u+(v-u)*su/(su-sv))
        poly=out
        if len(poly)<3: return 0.
    x=np.array(poly); return .5*abs(np.dot(x[:,0],np.roll(x[:,1],-1))-np.dot(x[:,1],np.roll(x[:,0],-1)))
for l in range(3):
    T=[]
    for k in P:
        if f'{k}_{l}_v' not in d: continue
        v,i=d[f'{k}_{l}_v'],d[f'{k}_{l}_i'].reshape(-1,3); t=v[i][:,:,:3]; m=np.round(v[i][:,0,9]*2)/2
        n=np.cross(t[:,1]-t[:,0],t[:,2]-t[:,0]); a=np.linalg.norm(n,axis=1)
        for q in np.nonzero(a>1e-3)[0]: T.append((k,m[q],t[q],n[q]/a[q],v[i][q,0,6:9]))
    cells=defaultdict(list)
    for q,(k,m,t,n,c) in enumerate(T):
        o=float(n@t[0]); key=tuple(np.round(n*20).astype(int))
        for s in (0,1): cells[key+(int(np.floor(o/.12+s*.5)),s)].append(q)
    seen=set(); H=[]
    for c in cells.values():
        if len(c)<2 or len(c)>4000: continue
        lo=np.array([T[q][2].min(0) for q in c]); hi=np.array([T[q][2].max(0) for q in c])
        for x in range(len(c)):
            for y in np.nonzero(np.all(lo[x+1:]<hi[x]-.02,1)&np.all(hi[x+1:]>lo[x]-.0-.07,1))[0]+x+1:
                a,b=c[x],c[y]
                if (a,b) in seen: continue
                seen.add((a,b)); A,B=T[a],T[b]
                gap=abs(float(A[3]@(B[2][0]-A[2][0])))
                if gap>.06: continue
                ax=int(np.argmax(abs(A[3]))); u=[r for r in range(3) if r!=ax]; s=clip(A[2][:,u],B[2][:,u])/abs(A[3][ax])
                if s>.02: H.append((s,A[0],A[1],B[0],B[1],gap,tuple(np.round(A[3],1)),np.round(np.maximum(A[2].min(0),B[2].min(0)),1),np.round(np.minimum(A[2].max(0),B[2].max(0)),1),float(abs(A[4]-B[4]).max())))
    H.sort(key=lambda h:-h[0]); diff=[h for h in H if h[2]!=h[4] or h[9]>.03]
    print('level',l,len(T),'triangles; overlapping',len(H),'places %.1f m2; of these looking different'%sum(h[0] for h in H),len(diff),'%.1f m2'%sum(h[0] for h in diff))
    for h in diff[:9]: print('   %.2f m2 piece %d mat %.1f / piece %d mat %.1f gap %.3f normal %s from %s to %s'%(h[0],h[1],h[2],h[3],h[4],h[5],h[6],h[7],h[8]))
