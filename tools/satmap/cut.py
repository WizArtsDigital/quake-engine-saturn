# Quake Engine - Sega Saturn port
# cut.py: cuts faces into four sided pieces for the other tools. Written for this port. GPL v2 or later.
import numpy as np
from bsp import *
def clean(p):               # drop repeated and collinear corners (left by id's map compiler)
    ch=True
    while ch and len(p)>3:
        ch=False
        for i in range(len(p)):
            a,b,c=p[i-1],p[i],p[(i+1)%len(p)]
            u,v=b-a,c-b; lu,lv=np.linalg.norm(u),np.linalg.norm(v)
            if lu<.02 or lv<.02 or (np.linalg.norm(np.cross(u,v))<.002*lu*lv and u@v>0):
                p=np.delete(p,i,0); ch=True; break
    return p
def split(p,d):             # split polygon by per-vertex signed distance
    A,B=[],[]; n=len(p)
    for i in range(n):
        j=(i+1)%n; a,b=d[i],d[j]
        if a>=-1e-3: A.append(p[i])
        if a<=1e-3: B.append(p[i])
        if (a>1e-3 and b<-1e-3) or (a<-1e-3 and b>1e-3):
            m=p[i]+(p[j]-p[i])*(a/(a-b)); A.append(m); B.append(m)
    return A,B
def grid(p,v,cell):
    out=[p]
    for ax in (0,1):
        nx=[]
        for q in out:
            s=q@v[ax][:3]+v[ax][3]; lo,hi=s.min(),s.max(); rest=q
            if hi-lo>cell*1.01:
                g=(np.floor(lo/cell+1e-3)+1)*cell
                while g<hi-4 and len(rest)>=3:
                    s=rest@v[ax][:3]+v[ax][3]
                    if g-s.min()>4:
                        A,B=split(rest,s-g)
                        if len(B)>=3: nx.append(np.array(B))
                        rest=np.array(A)
                    g+=cell
            if len(rest)>=3: nx.append(rest)
        out=nx
    return out
def quads(p):               # convex polygon -> 4-sided pieces, pieces as even as possible
    p=clean(p); n=len(p); r=[]
    idx=list(range(n))
    if n<=4: return [p]
    # try every starting corner, keep the one whose worst piece is best
    best=None
    for s in range(n):
        o=np.roll(p,-s,0); L=[]; w=1e9
        for i in range(1,n-1,2):
            q=o[[0,i,i+1]+([i+2] if i+2<n else [])]
            ar=.5*np.linalg.norm(sum(np.cross(q[k]-q[0],q[k+1]-q[0]) for k in range(1,len(q)-1)))
            w=min(w,ar); L.append(q)
        if best is None or w>best[0]+1e-6: best=(w,L)
    return best[1]
