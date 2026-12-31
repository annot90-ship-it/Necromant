#!/usr/bin/env python3
"""Кадры анимаций 3D-моделей одной картинкой: сбоку и спереди.

Пример:  python3 tools/model_preview.py assets/models/Skeleton_Tank.glb -o previews
Нужны numpy и Pillow. Игру и файлы моделей не меняет.
"""
import argparse, base64, io, json, os, struct, sys
import numpy as np
from PIL import Image, ImageDraw

CT={5120:'i1',5121:'u1',5122:'<i2',5123:'<u2',5125:'<u4',5126:'<f4'}
NC={'SCALAR':1,'VEC2':2,'VEC3':3,'VEC4':4,'MAT4':16}
FRAMES=5
WANTED=['Idle_A','Walking_A','Walking_B','Running_A','Running_B','Attack_Slash','Attack_Thrust','Attack_Ranged']


class Model:
    def __init__(s,path):
        data=open(path,'rb').read(); s.dir=os.path.dirname(path)
        if data[:4]==b'glTF':
            n=struct.unpack('<I',data[12:16])[0]; s.j=json.loads(data[20:20+n]); s.bufs=[data[28+n:]]
        else:
            s.j=json.loads(data); s.bufs=[s.uri(b['uri']) for b in s.j['buffers']]
        s.par={c:i for i,x in enumerate(s.j['nodes']) for c in x.get('children',[])}
        s.reset()
    def uri(s,u):
        if u.startswith('data:'): return base64.b64decode(u.split(',',1)[1])
        return open(os.path.join(s.dir,u),'rb').read()
    def reset(s):
        s.trs={i:[np.array(x.get('translation',[0,0,0]),float),np.array(x.get('rotation',[0,0,0,1]),float),
                  np.array(x.get('scale',[1,1,1]),float)] for i,x in enumerate(s.j['nodes'])}
        s.M={}
    def view(s,i):
        v=s.j['bufferViews'][i]; o=v.get('byteOffset',0)
        return s.bufs[v.get('buffer',0)][o:o+v['byteLength']], v
    def acc(s,i):
        a=s.j['accessors'][i]; raw,v=s.view(a['bufferView']); t=np.dtype(CT[a['componentType']]); n=NC[a['type']]
        st=v.get('byteStride',t.itemsize*n); off=a.get('byteOffset',0)
        out=np.stack([np.frombuffer(raw,t,n,off+k*st) for k in range(a['count'])])
        if a.get('normalized'): out=out/np.iinfo(t).max
        return out
    def pose(s,anim,part):
        """Поза клипа; part от 0 до 1."""
        s.reset()
        if anim is None: return
        times=[s.acc(x['input'])[:,0] for x in anim['samplers']]
        t=part*max(T.max() for T in times)
        for c in anim['channels']:
            if c['target']['path'] not in ('translation','rotation','scale'): continue
            sm=anim['samplers'][c['sampler']]; V=s.acc(sm['output']).astype(float)
            if sm.get('interpolation')=='CUBICSPLINE': V=V[1::3]
            k=int(np.argmin(abs(times[c['sampler']]-t)))
            s.trs[c['target']['node']][{'translation':0,'rotation':1,'scale':2}[c['target']['path']]]=V[k]
    def world(s,i):
        if i not in s.M:
            node=s.j['nodes'][i]
            if 'matrix' in node: M=np.array(node['matrix'],float).reshape(4,4).T
            else:
                t,q,sc=s.trs[i]; x,y,z,w=q/np.linalg.norm(q)
                R=np.array([[1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w)],[2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w)],
                            [2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)]])
                M=np.eye(4); M[:3,:3]=R*sc; M[:3,3]=t
            s.M[i]=s.world(s.par[i])@M if i in s.par else M
        return s.M[i]
    def material(s,m):
        mat=s.j['materials'][m] if m is not None else {}
        pbr=mat.get('pbrMetallicRoughness',{}); tex=None
        if 'baseColorTexture' in pbr:
            im=s.j['images'][s.j['textures'][pbr['baseColorTexture']['index']]['source']]
            raw=s.view(im['bufferView'])[0] if 'bufferView' in im else s.uri(im['uri'])
            tex=np.asarray(Image.open(io.BytesIO(raw)).convert('RGB'),float)
        col=np.array(pbr.get('baseColorFactor',[1,1,1,1])[:3],float)
        return tex, np.power(col,1/2.2)*255, mat.get('name')=='Glow'
    def parts(s,cache):
        out=[]
        for i,x in enumerate(s.j['nodes']):
            if 'mesh' not in x: continue
            for p in s.j['meshes'][x['mesh']]['primitives']:
                at=p['attributes']; V=s.acc(at['POSITION']); V=np.c_[V,np.ones(len(V))]
                if 'skin' in x and 'JOINTS_0' in at:
                    sk=s.j['skins'][x['skin']]; ib=s.acc(sk['inverseBindMatrices']).reshape(-1,4,4).transpose(0,2,1)
                    J=np.stack([s.world(n)@ib[k] for k,n in enumerate(sk['joints'])])
                    W=s.acc(at['WEIGHTS_0']).astype(float)
                    P=np.einsum('nij,nj->ni',(J[s.acc(at['JOINTS_0']).astype(int)]*W[:,:,None,None]).sum(1),V)[:,:3]
                else: P=(V@s.world(i).T)[:,:3]
                m=p.get('material')
                if m not in cache: cache[m]=s.material(m)
                tex,col,glow=cache[m]
                idx=s.acc(p['indices']).reshape(-1,3).astype(int) if 'indices' in p else np.arange(len(P)).reshape(-1,3)
                uv=s.acc(at['TEXCOORD_0']) if 'TEXCOORD_0' in at else np.zeros((len(P),2))
                out.append(dict(P=P,I=idx,uv=uv,tex=tex,col=col,glow=glow,tint=None))
        return out


def render(parts,yaw,mid_world,span,W=300,H=340,bg=(38,44,56)):
    S=2; w,h=W*S,H*S; img=np.zeros((h,w,3))+bg; z=np.full((h,w),-1e9)
    a=np.radians(yaw); R=np.array([[np.cos(a),0,-np.sin(a)],[0,1,0],[np.sin(a),0,np.cos(a)]])
    pt=np.radians(9); R=np.array([[1,0,0],[0,np.cos(pt),-np.sin(pt)],[0,np.sin(pt),np.cos(pt)]])@R
    L=np.array([-.4,.6,.7]); L/=np.linalg.norm(L); sc=h/span
    mid=np.array(mid_world)@R.T
    for p in parts:
        Q=p['P']@R.T; X=w/2+(Q[:,0]-mid[0])*sc; Y=h/2-(Q[:,1]-mid[1])*sc
        for t in p['I']:
            x=X[t];y=Y[t]
            x0,x1=max(int(x.min()),0),min(int(x.max())+2,w); y0,y1=max(int(y.min()),0),min(int(y.max())+2,h)
            den=(y[1]-y[2])*(x[0]-x[2])+(x[2]-x[1])*(y[0]-y[2])
            if x1<=x0 or y1<=y0 or abs(den)<1e-9: continue
            gx,gy=np.meshgrid(np.arange(x0,x1)+.5,np.arange(y0,y1)+.5)
            b0=((y[1]-y[2])*(gx-x[2])+(x[2]-x[1])*(gy-y[2]))/den; b1=((y[2]-y[0])*(gx-x[2])+(x[0]-x[2])*(gy-y[2]))/den; b2=1-b0-b1
            d=b0*Q[t[0],2]+b1*Q[t[1],2]+b2*Q[t[2],2]
            m=(b0>=-1e-6)&(b1>=-1e-6)&(b2>=-1e-6)&(d>z[y0:y1,x0:x1])
            if not m.any(): continue
            n=np.cross(Q[t[1]]-Q[t[0]],Q[t[2]]-Q[t[0]]); n/=np.linalg.norm(n)+1e-12
            if n[2]<0: n=-n
            sh=1.15 if p['glow'] else 0.55+0.6*max(0,n@L)
            if p['tex'] is not None:
                uv=b0[m,None]*p['uv'][t[0]]+b1[m,None]*p['uv'][t[1]]+b2[m,None]*p['uv'][t[2]]
                th,tw=p['tex'].shape[:2]; c=p['tex'][(uv[:,1]%1*th).astype(int),(uv[:,0]%1*tw).astype(int)]
            else: c=np.tile(p['col'],(m.sum(),1))
            if p['tint'] is not None:
                lum=c@[.3,.59,.11]; c=c*0.3+np.outer(lum/170,p['tint'])*0.7
            sub=img[y0:y1,x0:x1]; sub[m]=np.clip(c*sh,0,255); z[y0:y1,x0:x1][m]=d[m]
    return Image.fromarray(img.astype(np.uint8)).resize((W,H),Image.LANCZOS)


def sheet(path,outdir):
    g=Model(path); anims=g.j.get('animations',[])
    chosen=[a for w in WANTED for a in anims if a.get('name','').endswith(w)] or anims[:8] or [None]
    cache={}
    g.pose(None,0); P=np.vstack([p['P'] for p in g.parts(cache)])
    lo,hi=P.min(0),P.max(0); mid=(lo+hi)/2; span=max(hi-lo)*1.35
    rows=[]
    for a in chosen:
        frames=[]
        for yaw in (90,25):          # сбоку, спереди
            for k in range(FRAMES if a else 1):
                g.pose(a,k/FRAMES); frames.append(render(g.parts(cache),yaw,mid,span))
        row=Image.new('RGB',(frames[0].width*len(frames),frames[0].height))
        for k,f in enumerate(frames): row.paste(f,(k*f.width,0))
        ImageDraw.Draw(row).text((8,8),a.get('name','?') if a else 'без анимаций',fill=(255,220,120))
        rows.append(row)
    out=Image.new('RGB',(rows[0].width,sum(r.height for r in rows)))
    y=0
    for r in rows: out.paste(r,(0,y)); y+=r.height
    name=os.path.join(outdir,os.path.splitext(os.path.basename(path))[0]+'.png')
    out.save(name,optimize=True); print('готово:',name)


if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('models',nargs='+'); ap.add_argument('-o','--out',default='previews')
    args=ap.parse_args(); os.makedirs(args.out,exist_ok=True); failed=0
    for m in args.models:
        try: sheet(m,args.out)
        except Exception as e: failed+=1; print('не получилось:',m,e,file=sys.stderr)
    sys.exit(1 if failed==len(args.models) else 0)
