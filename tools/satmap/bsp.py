# Quake Engine - Sega Saturn port
# bsp.py: reads PAK and BSP files for the other tools. Written for this port. GPL v2 or later.
import struct, numpy as np
def pak(path):
    d=open(path,'rb').read(); o,l=struct.unpack('<ii',d[4:12]); f={}
    for i in range(l//64):
        e=d[o+i*64:o+i*64+64]; p,n=struct.unpack('<ii',e[56:]); f[e[:56].split(b'\0')[0].decode()]=d[p:p+n]
    return f
class Bsp:
    def __init__(s,b):
        L=[struct.unpack('<ii',b[4+i*8:12+i*8]) for i in range(15)]
        g=lambda i:b[L[i][0]:L[i][0]+L[i][1]]
        s.planes=np.frombuffer(g(1),dtype=[('n','<f4',3),('d','<f4'),('t','<i4')])
        s.verts=np.frombuffer(g(3),'<f4').reshape(-1,3)
        s.texinfo=np.frombuffer(g(6),dtype=[('v','<f4',(2,4)),('mip','<i4'),('fl','<i4')])
        s.faces=np.frombuffer(g(7),dtype=[('plane','<u2'),('side','<u2'),('fe','<i4'),('ne','<u2'),('ti','<u2'),('styles','u1',4),('lo','<i4')])
        s.light=g(8); s.edges=np.frombuffer(g(12),'<u2').reshape(-1,2); s.se=np.frombuffer(g(13),'<i4')
        s.models=np.frombuffer(g(14),dtype=[('mm','<f4',9),('hn','<i4',4),('vl','<i4'),('ff','<i4'),('nf','<i4')])
        t=g(2); n,=struct.unpack('<i',t[:4]); s.tex=[]
        for i in range(n):
            o,=struct.unpack('<i',t[4+i*4:8+i*4])
            if o<0: s.tex.append(None); continue
            nm=t[o:o+16].split(b'\0')[0].decode('latin1'); w,h,*of=struct.unpack('<6I',t[o+16:o+40])
            s.tex.append((nm,w,h,[np.frombuffer(t[o+of[m]:o+of[m]+(w>>m)*(h>>m)],'u1').reshape(h>>m,w>>m) for m in range(4)]))
    def poly(s,i):
        f=s.faces[i]; r=[]
        for k in range(f['ne']):
            e=s.se[f['fe']+k]; r.append(s.verts[s.edges[e][0] if e>=0 else s.edges[-e][1]])
        return np.array(r)
