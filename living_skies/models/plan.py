# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
# plan.py <out.png>: the seven radar bases from above (x to the right as in the game, the game's z upward), tanks as red circles with their heading
import sys
import numpy as np
from PIL import Image,ImageDraw
src=open('make_yard.py').read(); ns={}; i=src.index('SITES = {'); exec(src[i:src.index("BASE = SITES")],ns)
o=Image.new('RGB',(2100,1320),(150,105,80)); D=ImageDraw.Draw(o); big=np.load('../tests/runs/big.npz')
for k,w in enumerate((64,65,66,67,68,69,70)):
    y=np.load('../tests/runs/yard%d.npz'%w); S=1.75 if k<3 else 2.; X,Y=(k*700+320,440) if k<3 else ((k-3)*525+270,1080)
    pt=lambda x,z:(X+x*S,Y+z*S)
    t=y['18_1_v'][y['18_1_i'].reshape(-1,3)]
    if k<3: t=np.concatenate([t]+[big['%d_1_v'%p][big['%d_1_i'%p].reshape(-1,3)] for p in (10,11,12,14,15)])
    t=t[np.argsort(t[:,:,1].max(1))]
    for q in t: D.polygon([pt(a[0],a[2]) for a in q],fill=tuple(int(255*min(1,c*(1.2+.4*q[0,4]))) for c in q[0,6:9]))
    for x,z,(a,b) in ns['SITES'][w]['tanks']: D.ellipse([*pt(x-7,z-7),*pt(x+7,z+7)],fill=(200,0,0)); D.line([pt(x,z),pt(x+a*20,z+b*20)],fill=(255,255,0),width=4)
    D.text((X-250,Y-(340 if k<3 else 180)),'object %d'%w,fill=(255,255,255))
o.save(sys.argv[1])
