# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""objects.py <ram.bin> [ids...]: the game's objects in a memory copy (PS2X_RAM_DUMP): their pieces, places and models.
A node is 0x130 bytes: +0 flags (<0 hidden), +4 parent, +8 child, +C model, +10 turn, +20 place, +30 matrix, +80 matrix in the world,
+CC first model number, +CE pieces, +DA number of the model when destroyed."""
import struct,sys
d=open(sys.argv[1],'rb').read()
u=lambda a:struct.unpack_from('<I',d,a)[0]; h=lambda a:struct.unpack_from('<h',d,a)[0]; f=lambda a,n:struct.unpack_from('<%df'%n,d,a)
GP=0x49EC70; objs=u(GP-0x5C28); base=u(GP-0x6604); table=0x2DCC60
def model(i): return None if i<0 or u(table+i*4)==0xFFFFFFFF else (base+u(table+i*4)*16)&0xFFFFFFF
if __name__=='__main__':
    ids=[int(x) for x in sys.argv[2:]] or range(256)
    print('objects %x, models %x'%(objs,base))
    for i in ids:
        o=objs+i*0x130
        if u(o+0xC)==0 and u(o+8)==0: continue
        print(i,'flags %x child %x model %x'%(u(o),u(o+8),u(o+0xC)),'place %.1f %.1f %.1f'%f(o+0x20,3),'turn %.2f %.2f %.2f'%f(o+0x10,3),'cc %d ce %d da %d'%(h(o+0xCC),h(o+0xCE),h(o+0xDA)))
        if len(sys.argv)>2 and u(o+8):
            n=u(o+8)
            for k in range(max(h(o+0xCE),0)):
                p=n+k*0x130
                print('   %d at %x flags %x parent %x next %x model %x cc %d da %d'%(k,p,u(p),u(p+4),u(p+8),u(p+0xC),h(p+0xCC),h(p+0xDA)),'turn %.2f %.2f %.2f'%f(p+0x10,3),'place %.1f %.1f %.1f'%f(p+0x20,3))
