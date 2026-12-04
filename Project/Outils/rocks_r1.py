# R1 (brief 3.35 register, Prophete 15 nov.): the desert rocks, redone.
# Prophete's method: few rocks, in groups like real Mars photos (boulder fields at the foot of slopes, small groups,
# a few scattered pieces); every rock lies on a flat side, sunk 10-25 % into the sand, and carries its texture.
# Instead of a short physics drop that froze rocks on an edge, each rock is put in one of its real rest poses:
# the convex hull of the mesh is tipped onto every face, a face is kept only if the centre of mass falls inside
# the contact patch (what a physics drop settles on), and flat, wide contacts are preferred. The face is laid on
# the ground's slope, the rock is turned at random about the ground normal, sunk, and lowered until no bottom
# corner floats. Output: Project/Content/Data/Rocks_baked.json, read by MJPlaceBakedRocks (MJRockBake.cpp).
#
# Run with a desktop Python 3 (numpy, scipy, trimesh, networkx), not inside Unreal:
#   1. in the open editor: py "<Project>/Outils/rocks_r1_unreal.py"  -> %TEMP%/rock_verts.json (export_verts)
#   2. python rocks_r1.py <dir with rock_verts.json>   (reads Site.json, Props15.json, Terrain/Heightmap.r16)
#   3. in the editor: rocks_r1_unreal.check() traces the real landscape under every rock bottom.
# Seed 335. The previous physics bake is kept beside it as Rocks_baked_v1.json.
import os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
WORK = sys.argv[1] if len(sys.argv) > 1 else os.environ.get("TEMP", ".")
DATA = os.path.join(HERE, "..", "Content", "Data")
os.chdir(WORK)
for name, src in (("Site.json", os.path.join(DATA, "Site.json")), ("Props15.json", os.path.join(DATA, "Props15.json")),
                  ("Heightmap.r16", os.path.join(HERE, "Terrain", "Heightmap.r16"))):
    if not os.path.exists(name) and os.path.exists(src):
        import shutil; shutil.copy(src, name)

# ------------------------------------------------------------------------------------------- rest poses
import json, numpy as np, trimesh
from scipy.spatial import ConvexHull
V=json.load(open('rock_verts.json'))
out={}
for name,d in V.items():
    P=np.array(d['pts'],float)
    hull=trimesh.convex.convex_hull(P)
    com=hull.center_mass
    T,prob=trimesh.poses.compute_stable_poses(hull, center_mass=com, sigma=0.0, n_samples=1, threshold=0.0)
    poses=[]
    for t,p in zip(T,prob):
        Q=(t[:3,:3]@P.T).T+t[:3,3]
        z=Q[:,2]; H=z.max()-z.min()
        c=Q[z<z.min()+max(0.6,0.02*H)][:,:2]
        area=ConvexHull(c).volume if len(c)>=3 else 0.0
        # normal (local) of the resting plane pointing down: R^T * (0,0,-1)
        n=t[:3,:3].T@np.array([0,0,-1.0])
        # stability margin: distance from COM projection to contact polygon edge
        comw=(t[:3,:3]@com)+t[:3,3]
        marg=0.0
        if len(c)>=3:
            hh=ConvexHull(c); eq=hh.equations
            marg=float(-(eq[:,:2]@comw[:2]+eq[:,2]).max())
        poses.append(dict(n=n.tolist(),prob=float(p),area=float(area),H=float(H),marg=marg))
    ext=P.max(0)-P.min(0)
    poses.sort(key=lambda q:-q['prob'])
    out[name]=dict(com=com.tolist(),ext=ext.tolist(),poses=poses[:12])
    top=poses[:4]
    print(f"{name:28s} ext={np.round(ext).astype(int)} npose={len(poses)} "+"  ".join(f"p{q['prob']:.2f}/A{q['area']:.0f}/m{q['marg']:.0f}/H{q['H']:.0f}" for q in top))
json.dump(out,open('poses.json','w'))

# ------------------------------------------------------------------------------------------- layout
# R1 rock layout: clusters like real Mars photos, each rock resting on a stable flat side, sunk 10-25 %.
import json, math, numpy as np
from scipy.spatial import ConvexHull
rng=np.random.default_rng(335)
S=json.load(open('Site.json')); V=json.load(open('rock_verts.json')); POS=json.load(open('poses.json'))
P15=json.load(open('Props15.json'))
H=np.fromfile('Heightmap.r16','<u2').reshape(1009,1009).astype(float)
ZM=(H-32768)*100/128/100.0   # metres
Q=200000.0/1008.0/100.0       # metres per quad
def ground(x,y):
    fx=(x+1000)/Q; fy=(y+1000)/Q
    i=int(math.floor(fx)); j=int(math.floor(fy)); tx=fx-i; ty=fy-j
    a=ZM[j,i]; b=ZM[j,i+1]; c=ZM[j+1,i]; d=ZM[j+1,i+1]
    # UE landscape quads: triangles split on the diagonal; bilinear is within mm on this smooth ground
    return (a*(1-tx)+b*tx)*(1-ty)+(c*(1-tx)+d*tx)*ty
def normal(x,y,e=0.6):
    gx=(ground(x+e,y)-ground(x-e,y))/(2*e); gy=(ground(x,y+e)-ground(x,y-e))/(2*e)
    n=np.array([-gx,-gy,1.0]); return n/np.linalg.norm(n)
gyy,gxx=np.gradient(ZM,Q); SLOPE=np.degrees(np.arctan(np.hypot(gxx,gyy)))
def slope(x,y): return SLOPE[int(round((y+1000)/Q)),int(round((x+1000)/Q))]
def downhill(x,y):
    gx=(ground(x+2,y)-ground(x-2,y)); gy=(ground(x,y+2)-ground(x,y-2)); v=-np.array([gx,gy]); n=np.linalg.norm(v)
    return v/n if n>1e-6 else None

# ---------------- clear zones (same sources as MJRockBake RkLoadClear, a little stricter)
OUTER=S['rocks'].get('outer',465); CLEAR=S['rocks'].get('clear',13)
disks=[]; rects=[]; segs=[]
cp=S['cityPlan']; PADEX=cp['safety']['padExclusionM']
for p in cp['parcels']:
    if p.get('underground'): continue
    x,y,w,h=p['x'],p['y'],p.get('w',0),p.get('h',0)
    if p['type']=='pad': disks.append((x,y,PADEX)); continue
    m=CLEAR if p['type'] in ('drill','ice_station') else 6.0   # every tier: later buildings rise on these parcels
    if p.get('shape')=='rect': rects.append((x,y,p.get('yaw',0),h/2+m,w/2+m))
    else: disks.append((x,y,max(w,h)/2+m))
for l in cp['lines']:
    k=l.get('kind'); pts=l.get('points') or []
    if k=='road': r=12.0
    elif k in ('convoy','convoy_other','robot'): r=7.0
    elif k in ('aqueduct','pipe'): r=5.0
    else: continue   # tunnels are underground
    for a,b in zip(pts,pts[1:]):
        if isinstance(a,list) and isinstance(b,list): segs.append((a[0],a[1],b[0],b[1],r))
for t in S['things']:
    if t.get('parent') or 'x' not in t: continue
    disks.append((t['x'],t['y'],CLEAR+4))
for r in S['robots']: disks.append((r['x'],r['y'],10))
for p in P15['props']:
    if 'x' in p: disks.append((p['x'],p['y'],6))
def seg_d(x,y,s):
    x0,y0,x1,y1,_=s; ax,ay=x1-x0,y1-y0; L=ax*ax+ay*ay; t=0 if L<1e-4 else max(0,min(1,((x-x0)*ax+(y-y0)*ay)/L))
    return math.hypot(x-x0-ax*t,y-y0-ay*t)
def blocked(x,y,rad=0.0):
    if x*x+y*y>(OUTER-rad)**2: return True
    for dx,dy,r in disks:
        if (x-dx)**2+(y-dy)**2<(r+rad)**2: return True
    for cx,cy,yaw,hn,he in rects:
        a=math.radians(yaw); fx,fy=math.cos(a),math.sin(a); ddx,ddy=x-cx,y-cy
        if abs(ddx*fx+ddy*fy)<=hn+rad and abs(-ddx*fy+ddy*fx)<=he+rad: return True
    for s in segs:
        if seg_d(x,y,s)<s[4]+rad: return True
    return False

# ---------------- meshes and sizes
WHOLE_BIG=['SM_Rock_C','SM_Rock_Boulder','SM_Rock_Block','SM_Rock_Ventifact','SM_Rock_B','SM_Rock_Layered','SM_Rock_C_Broken_01','SM_Rock_C_Broken_02','SM_Rock_Boulder_Broken_01','SM_Rock_Boulder_Broken_02']
MED=['SM_Rock_A','SM_Rock_B','SM_Rock_Block','SM_Rock_Boulder','SM_Rock_C','SM_Rock_Ventifact','SM_Rock_Layered','SM_Rock_Slab']+[n for n in V if '_Broken_' in n]
SMALL=['SM_Rock_A','SM_Rock_Pebble','SM_Rock_Shard','SM_Rock_B','SM_Rock_Block','SM_Rock_Ventifact']+[n for n in V if '_Broken_' in n]
CHIP=[n for n in V if '_Chip_' in n]
GRAVEL=['SM_Rock_Pebble','SM_Rock_Shard','SM_Rock_A']+CHIP
SIZE={'big':(1.5,2.8),'medium':(0.45,1.1),'small':(0.14,0.40),'chip':(0.15,0.45),'gravel':(0.05,0.12)}
PTS={n:np.array(V[n]['pts'],float) for n in V}
use=[]   # pick counts to spread meshes
from collections import Counter
picks=Counter()
def pick(pool):
    w=np.array([1.0/(1+picks[n]) for n in pool]); w/=w.sum(); n=pool[rng.choice(len(pool),p=w)]; picks[n]+=1; return n
def choose_pose(name):
    ps=POS[name]['poses']; amax=max(p['area'] for p in ps)
    ext=min(POS[name]['ext'])
    ok=[p for p in ps if p['area']>=0.35*amax and p['marg']>=0.08*ext and p['prob']>0.01]
    if not ok: ok=sorted(ps,key=lambda p:-p['area'])[:1]
    w=np.array([p['prob']*math.sqrt(p['area']/amax) for p in ok]); w/=w.sum()
    return ok[rng.choice(len(ok),p=w)]
def rot_to(a,b):
    a=a/np.linalg.norm(a); b=b/np.linalg.norm(b); v=np.cross(a,b); c=float(a@b)
    if c<-0.999999:
        ax=np.cross(a,[1,0,0]); ax=ax if np.linalg.norm(ax)>1e-6 else np.cross(a,[0,1,0]); ax/=np.linalg.norm(ax)
        return 2*np.outer(ax,ax)-np.eye(3)
    vx=np.array([[0,-v[2],v[1]],[v[2],0,-v[0]],[-v[1],v[0],0]])
    return np.eye(3)+vx+vx@vx/(1+c)
def axis_rot(n,ang):
    n=n/np.linalg.norm(n); K=np.array([[0,-n[2],n[1]],[n[2],0,-n[0]],[-n[1],n[0],0]])
    return np.eye(3)+math.sin(ang)*K+(1-math.cos(ang))*K@K
def ue_rotator(R):
    pitch=math.degrees(math.asin(max(-1,min(1,R[2,0]))))
    yaw=math.degrees(math.atan2(R[1,0],R[0,0]))
    roll=math.degrees(math.atan2(-R[2,1],R[2,2]))
    return pitch,yaw,roll
placed=[]   # (x,y,r,kind)
rocks=[]
def free(x,y,r,kind):
    if kind in ('gravel','chip','small'): return True
    for px,py,pr,pk in placed:
        if pk in ('big','medium') and (x-px)**2+(y-py)**2<(0.8*(r+pr))**2: return False
    return True
def add(kind,x,y,group,name=None,size=None):
    name=name or pick({'big':WHOLE_BIG,'medium':MED,'small':SMALL,'chip':CHIP,'gravel':GRAVEL}[kind])
    ext=np.array(POS[name]['ext'])/100.0
    size=size or math.exp(rng.uniform(*np.log(SIZE[kind])))
    s=size/ext.max()
    jit=1+rng.uniform(-0.12,0.12,3)
    sc=s*jit
    rad=0.5*max(ext[0]*sc[0],ext[1]*sc[1])
    if blocked(x,y,rad+1.0) or not free(x,y,rad,kind): return False
    pose=choose_pose(name)
    n=np.array(pose['n'])
    Sm=np.diag(sc)
    nn=np.linalg.inv(Sm)@n; nn/=np.linalg.norm(nn)      # rest-plane normal after the per-axis scale
    q=PTS[name]/100.0*sc                                  # scaled local points, metres
    N=normal(x,y)
    R=rot_to(nn,-N)
    R=axis_rot(N,rng.uniform(0,2*math.pi))@R
    W=(R@q.T).T
    h=W@N; Hh=h.max()-h.min()
    contact=W[h<h.min()+max(0.006,0.03*Hh)]
    cxy=contact.mean(0)
    bury=rng.uniform(0.10,0.25)*Hh
    if kind=='gravel': bury=rng.uniform(0.15,0.35)*Hh
    # place the contact patch on the ground, then sink along the ground normal
    gx,gy=x,y
    L=np.array([gx,gy,ground(gx,gy)])-cxy-N*bury
    Wp=W+L
    # no corner of the rock floats: lower it until every low point is in the sand
    low=Wp[h<h.min()+0.9*bury]
    if len(low):
        idx=rng.choice(len(low),min(80,len(low)),replace=False)
        gap=max(p[2]-ground(p[0],p[1]) for p in low[idx])
        if gap>-0.01: L[2]-=gap+0.01
    p,yw,rl=ue_rotator(R)
    placed.append((x,y,rad,kind))
    rocks.append(dict(m=name,k=kind,g=group,x=round(float(L[0]),3),y=round(float(L[1]),3),z=round(float(L[2]),3),
                      p=round(p,3),yaw=round(yw,3),r=round(rl,3),sx=round(float(sc[0]),4),sy=round(float(sc[1]),4),sz=round(float(sc[2]),4),
                      t=0.5,d=0.5,w=0.0,bury=round(float(bury/Hh),3),h=round(float(Hh),3),
                      R=[[round(float(v),6) for v in row] for row in R]))
    return True

# ---------------- where: boulder fields at the foot of slopes, small groups, a few scattered rocks
def noise_field():
    g=rng.normal(size=(24,24)); from scipy.ndimage import zoom, gaussian_filter
    return gaussian_filter(zoom(g,40,order=3),8)
NF=noise_field()
def stony(x,y):
    i=int((x+480)/960*959); j=int((y+480)/960*959); i=min(max(i,0),959); j=min(max(j,0),959)
    return NF[j,i]
cands=[]
for _ in range(20000):
    a=rng.uniform(0,2*math.pi); rr=OUTER*math.sqrt(rng.uniform(0.02,1)); x,y=rr*math.cos(a),rr*math.sin(a)
    if blocked(x,y,14): continue
    sc=stony(x,y)+0.12*min(slope(x,y),20)
    cands.append((sc,x,y))
cands.sort(reverse=True)
def spaced(lst,n,minD,exist=()):
    out=list(exist)
    for sc,x,y in lst:
        if all((x-a)**2+(y-b)**2>minD*minD for a,b in out): out.append((x,y))
        if len(out)>=n+len(exist): break
    return out[len(exist):]
fields=spaced(cands,12,70)
groups=spaced(cands[len(cands)//8:],18,45,fields)
# a group in view of the capsule start (Prophete looks there first)
cap=(40,-210)
near=[(sc,x,y) for sc,x,y in cands if 22<math.hypot(x-cap[0],y-cap[1])<45]
start_group=near[0][1:] if near else (70.0,-228.0)
G=0
def field(cx,cy,G,scale=1.0):
    dh=downhill(cx,cy)
    nb=rng.integers(2,4) if scale>=1 else rng.integers(0,2)
    anchors=[]
    for _ in range(int(nb)):
        for _t in range(12):
            a=rng.uniform(0,2*math.pi); r=rng.uniform(0,4); x,y=cx+r*math.cos(a),cy+r*math.sin(a)
            if add('big',x,y,G): anchors.append((x,y)); break
    if not anchors: anchors=[(cx,cy)]
    nm=int(rng.integers(6,10)*scale)
    for _ in range(nm):
        ax,ay=anchors[rng.integers(len(anchors))]
        for _t in range(10):
            a=rng.uniform(0,2*math.pi); r=rng.uniform(1.5,5.5)*(1 if scale>=1 else 0.7)
            off=np.array([math.cos(a),math.sin(a)])*r
            if dh is not None and rng.random()<0.5: off+=dh*rng.uniform(1,4)
            if add('medium',ax+off[0],ay+off[1],G): break
    ns=int(rng.integers(20,30)*scale)
    for _ in range(ns):
        ax,ay=anchors[rng.integers(len(anchors))]
        r=abs(rng.normal(0,5.0))+1.0; a=rng.uniform(0,2*math.pi)
        off=np.array([math.cos(a),math.sin(a)])*r
        if dh is not None: off+=dh*abs(rng.normal(0,4))   # talus: more pieces downslope
        add('small',ax+off[0],ay+off[1],G)
    for ax,ay in anchors:
        for _ in range(int(rng.integers(2,5))):
            a=rng.uniform(0,2*math.pi); r=rng.uniform(0.8,2.5)
            add('chip',ax+r*math.cos(a),ay+r*math.sin(a),G)
    for _ in range(int(rng.integers(12,20)*scale)):
        ax,ay=anchors[rng.integers(len(anchors))]
        r=abs(rng.normal(0,3.5))+0.5; a=rng.uniform(0,2*math.pi)
        add('gravel',ax+r*math.cos(a),ay+r*math.sin(a),G)
for cx,cy in fields: G+=1; field(cx,cy,G,1.0)
for cx,cy in groups: G+=1; field(cx,cy,G,0.45)
if start_group: G+=1; field(start_group[0],start_group[1],G,0.6)
# scattered float rocks, denser on stony ground, almost none on the sand
n_sc=0
while n_sc<130:
    a=rng.uniform(0,2*math.pi); rr=OUTER*math.sqrt(rng.uniform(0.02,1)); x,y=rr*math.cos(a),rr*math.sin(a)
    if rng.random()>0.25+stony(x,y)*1.5: continue
    if add('small' if rng.random()<0.8 else 'medium',x,y,0): n_sc+=1
cnt=Counter(r['k'] for r in rocks)
meta=dict(version=2,method='stable flat side (convex hull rest poses, centre of mass inside the contact patch), sunk 10-25 % into the sand, no corner above the ground',
          seed=335,units='m',n=len(rocks),nBig=cnt['big'],nMedium=cnt['medium'],nSmall=cnt['small'],nChip=cnt['chip'],nGravel=cnt['gravel'],
          nField=len(fields),nGroup=len(groups)+(1 if start_group else 0),nIsolated=n_sc,startGroup=start_group)
json.dump(dict(meta=meta,rocks=rocks),open('plan.json','w'))
print(meta); print('start group at',start_group); print('meshes used',len(picks))

# ------------------------------------------------------------------------------------------- write
import json
from collections import Counter
p=json.load(open('plan.json'))
m=p['meta']; keys=['m','k','x','y','z','p','yaw','r','sx','sy','sz','t','d','w','g','bury']
by=Counter(r['m'] for r in p['rocks'])
lines=['\t\t'+json.dumps({k:r[k] for k in keys},separators=(',',':')) for r in p['rocks']]
head={k:m[k] for k in ['version','method','seed','units','n','nBig','nMedium','nSmall','nChip','nGravel','nField','nGroup','nIsolated']}
head['tool']='Project/Outils/rocks_r1.py (layout + rest poses), applied by MJPlaceBakedRocks'
head['byMesh']=dict(sorted(by.items()))
s='{\n'+',\n'.join('\t'+json.dumps(k)+':'+json.dumps(v,ensure_ascii=False) for k,v in head.items())+',\n\t"rocks":[\n'+',\n'.join(lines)+'\n\t]\n}\n'
open(os.path.join(DATA,'Rocks_baked.json') if os.path.isdir(DATA) else 'Rocks_baked.json','w').write(s)
json.dump([{k:r[k] for k in ['m','x','y','z','p','yaw','r','sx','sy','sz','R','h','bury','k']} for r in p['rocks']],open('check.json','w'))
print('written',len(p['rocks']))
