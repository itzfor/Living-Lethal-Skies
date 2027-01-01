# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""read_model.py <ram.bin> <object> <out.npz> [out.png]: the game's own shape of an object, piece by piece, from a memory copy.
A model is a VIF list: V3-32 vectors in threes (place, normal, texture place), then one byte a corner: not 0 = a new strip starts.
Corners are given in the whole object's axes; a node turns about its pivot (+0x70 = minus the pivot)."""
import struct,sys,os
import numpy as np
import importlib.util
spec=importlib.util.spec_from_file_location('objects',os.path.join(os.path.dirname(os.path.abspath(__file__)),'objects.py')); ob=importlib.util.module_from_spec(spec); spec.loader.exec_module(ob)
d,u,h,f=ob.d,ob.u,ob.h,ob.f

def model(at):
    """triangles (n,3,8), TEX0 of each"""
    tag=u(at); end=at+16+(tag&0xFFFF)*16; p=at+8
    tris=[]; tex=[]; tex0=0; pend=None; code=[]
    while p<end:
        c=u(p); p+=4; cmd=(c>>24)&0x7F; num=(c>>16)&0xFF or 256
        if cmd>=0x60:
            vn=(cmd>>2)&3; vl=cmd&3; bits=(32>>vl)*(vn+1); size=(bits*num+31)//32*4; data=d[p:p+size]
            if vn==3 and vl==0:
                q=np.frombuffer(data,'<u4').reshape(-1,4)
                for r in q:
                    if r[2]==6: tex0=int(r[0])|int(r[1])<<32
                if num>4 and num%3==1 and q[0,1]&0xF0000000==0x30000000 and (q[0,0]&0x7FFF)*3==num-1: # already lit (bases of 4, 13): a head, then place, colour, texture; the last word marks a strip
                    w=np.frombuffer(data,'<f4').reshape(-1,4)[1:].reshape(-1,3,4); fl=q[3::3,3]; s=0; flip=0
                    v=np.concatenate([w[:,0,:3],np.zeros((len(w),3),'f4'),w[:,2,:2]],1)
                    for k in range(len(v)):
                        if fl[k]: s=k; flip=(int(fl[k])>>5)&1
                        if k-s>=2: tris.append(v[[k-2,k-1,k] if ((k-s)&1)^flip==0 else [k-1,k-2,k]]); tex.append(tex0)
            elif vn==2 and vl==0: pend=np.frombuffer(data,'<f4').reshape(-1,3)
            elif vn==0 and vl==2 and pend is not None:
                fl=np.frombuffer(data,'u1')[:num]; each=len(pend)//num; pend=pend[:num*each].reshape(num,each,3) # 3: place, normal, texture; 4: a colour before the texture (buildings, ships)
                v=np.concatenate([pend[:,0],pend[:,1],pend[:,-1,:2]],1); s=0; flip=0
                for k in range(len(v)):
                    if fl[k]: s=k; flip=(fl[k]>>5)&1
                    if k-s>=2:
                        a,b,c3=(k-2,k-1,k) if ((k-s)&1)^flip==0 else (k-1,k-2,k)
                        tris.append(v[[a,b,c3]]); tex.append(tex0)
                pend=None
            p+=size
        elif cmd==0x20: p+=4
        elif cmd in (0x30,0x31): p+=16
        elif cmd==0x4A: p+=((c>>16)&0xFF)*8
        elif cmd in (0x50,0x51): p+=(c&0xFFFF)*16
        code.append(cmd)
    return np.array(tris,'f4').reshape(-1,3,8),np.array(tex,'u8'),code

def pieces(i):
    o=ob.objs+i*0x130; n=u(o+8); at={}; out=[]
    for k in range(h(o+0xCE)):
        q=n+k*0x130; par=u(q+4); at[q]=(at[par] if par in at else np.zeros(3))+np.array(f(q+0x20,3))
        out.append((k,-np.array(f(q+0x70,3)),par,u(q+0xC)))
    return out,n

if __name__=='__main__':
    ps,n=pieces(int(sys.argv[2])); save={}; seen=set()
    for k,at,par,m in ps:
        if not m: continue
        t,x,code=model(m)
        if not len(t): print('piece %2d: a shape this reader does not know'%k); continue
        save['p%d'%k]=t; save['x%d'%k]=x; save['a%d'%k]=at
        w=t[:,:,:3].reshape(-1,3)
        print('piece %2d on %2d: %3d triangles, textures %s, box %s .. %s pivot %s'%(k,(par-n)//0x130 if par>=n else -1,len(t),['%x/%d'%(v&0x3FFF,(v>>37)&0x3FFF) for v in np.unique(x)],np.round(w.min(0),1),np.round(w.max(0),1),np.round(at,1)))
    np.savez(sys.argv[3],**save)
    if len(sys.argv)>4:
        import matplotlib; matplotlib.use('Agg'); import matplotlib.pyplot as plt
        from mpl_toolkits.mplot3d.art3d import Poly3DCollection
        fig=plt.figure(figsize=(18,6.5)); col=plt.cm.tab20(np.arange(20))
        for s,(el,az) in enumerate(((5,-60),(5,120),(5,30))):
            ax=fig.add_subplot(1,3,s+1,projection='3d')
            for k,at,par,m in ps:
                if m:
                    v=save['p%d'%k][:,:,:3]; ax.add_collection3d(Poly3DCollection(np.stack([v[...,0],v[...,2],-v[...,1]],-1),facecolor=col[k%20],edgecolor='k',linewidth=.2))
                    c=(v.reshape(-1,3).min(0)+v.reshape(-1,3).max(0))/2; ax.text(c[0],c[2],-c[1],str(k),fontsize=11)
            R=float(sys.argv[5]) if len(sys.argv)>5 else 50; ax.set_xlim(-R,R); ax.set_ylim(-R,R); ax.set_zlim(0,2*R); ax.view_init(el,az)
        plt.tight_layout(); plt.savefig(sys.argv[4],dpi=75)
