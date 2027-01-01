# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""duplicates.py <ram copy> <land.bin> <object> <object> ...: are these objects of the game true duplicates?
Compares piece by piece: the model's bytes, turn, place and pivot in the object; then what stands within 400 m (place, heading, kind) and the
land round each. Only what is the same everywhere may be built once; the rest needs its own plan."""
import struct,sys,math,hashlib
import numpy as np
d=open(sys.argv[1],'rb').read(); g=lambda f,o,n=1:struct.unpack_from('<%d%s'%(n,f),d,o&0x1FFFFFF)
L=np.fromfile(sys.argv[2],'<f4').reshape(321,321); gp=0x49EC70; T=g('I',gp-0x5C28)[0]; who=[int(v) for v in sys.argv[3:]]
def land(x,z):
    u,v=(x+10496)/64,(10496-z)/64; i,j=int(u),int(v); a,b=u-i,v-j
    return float((L[j,i]*(1-a)+L[j,i+1]*a)*(1-b)+(L[j+1,i]*(1-a)+L[j+1,i+1]*a)*b)
def pieces(o):
    r=[]; p=T+o*0x130; first=p; n=g('h',p+0xCE)[0]; q=g('I',p+8)[0]&0x1FFFFFF
    for k in range(n):
        m=g('I',q+0xC)[0]&0x1FFFFFF; r.append((m,[round(v,3) for v in g('f',q+0x10,3)],[round(v,3) for v in g('f',q+0x20,3)],[round(v,3) for v in g('f',q+0x70,3)],g('h',q+0xDA)[0])); q+=0x130
    return r
A={o:pieces(o) for o in who}; ref=A[who[0]]
for o in who:
    p=T+o*0x130; x,y,z=g('f',p+0x20,3); print('\n== object',o,'at',x,y,z,'turn',[round(v,3) for v in g('f',p+0x10,3)],'first model',g('h',p+0xCC)[0],'pieces',len(A[o]),'land',round(land(x,z),1))
    for k,(a,b) in enumerate(zip(ref,A[o])):
        same=a[0]==b[0] or d[a[0]:a[0]+2048]==d[b[0]:b[0]+2048]
        if not same or a[1:]!=b[1:]: print('  piece',k,'DIFFERS: model','same' if same else 'other','turn',a[1],b[1],'place',a[2],b[2],'pivot',a[3],b[3],'da',a[4],b[4])
    near=[]
    for i in range(0,256):
        q=T+i*0x130; X,Y,Z=g('f',q+0x20,3); h=g('h',q+0xCC,2)
        if i==o or h[1]<=0 or not math.hypot(X-x,Z-z)<400: continue
        f=g('f',q+0x50,3); near.append((i,h[0],h[1],round(X-x,1),round(Z-z,1),round(Y-y,1),'heading %.2f %.2f'%(f[0],f[2])))
    for v in near: print('  near',v)
    print('  land',[[round(land(x+a,z+b)+y,1) for a in range(-150,151,50)] for b in range(-150,151,50)])
