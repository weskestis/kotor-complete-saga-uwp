# SPDX-License-Identifier: GPL-3.0-or-later
"""Pose and pack PC meshes from the user's install, without embedding them in the application."""
from readk import game,getref,entries,struct,dec
from functools import lru_cache
import numpy as np

def read(b,i,fmt='I'):
    v=struct.unpack_from('<'+fmt,b,i)
    return v[0] if len(v)==1 else v

@lru_cache(None)
def table(name):
    b=getref(name,2017)
    cols=dec(b[9:]).strip().split('\t')
    i=b.index(0,9)+1
    count=read(b,i)
    i+=4
    out={}
    for r in range(count):
        end=b.index(9,i)
        out[int(b[i:end])]={}
        i=end+1
    offset=i+count*len(cols)*2+2
    for row in out.values():
        for col in cols:
            a=offset+read(b,i,'H')
            row[col]=dec(b[a:b.index(0,a)])
            i+=2
    return out

def a32(b,offset,count):
    return struct.unpack_from('<%dI'%count,b,offset)

class Model:
    def __init__(self,name):
        self.name=name
        self.m=getref(name,2002)[12:]
        self.x=getref(name,3008) if (name,3008) in entries else None
        m=self.m
        self.parent=dec(m[136:168])
        self.names=[dec(m[n:n+64]) for n in a32(m,*read(m,184,'2I'))]
        self.anims={dec(m[a+8:a+40]):a for a in a32(m,*read(m,88,'2I'))}
        self.nodes=list(self.tree(0))

    def tree(self,header):
        m=self.m
        def visit(node,parent):
            name=self.names[read(m,node+4,'H')]
            yield name,node,parent
            for off in a32(m,*read(m,node+44,'2I')):
                yield from visit(off,name)
        return visit(read(m,header+40),None)

npcs={'trask':378,'trask_run':378,'trask_attack':378,'carth':6,'sith':28,'heavy':44,'crew':355,'droid':66,'astro':57,'bandon':184,'apprentice':41,'jedi':30,'fallen':30}
props={'chest':39,'backpack':3,'box':72,'parts':74,'body':89,'panel':23,'workbench':169,'cot':5}

@lru_cache(None)
def texture_map():
    out={}
    for path in sorted((game/'TexturePacks').glob('*.erf')):
        with path.open('rb') as src:
            count,_,keys,off=read(src.read(160),16,'4I')
            src.seek(keys);keys=src.read(count*24)
            src.seek(off);loc=src.read(count*8)
            for i in range(count):
                name,idx,typ=read(keys,i*24,'16sIH')
                if typ not in (3007,3):continue
                out.setdefault(dec(name),(path,*read(loc,idx*8,'2I'),typ))
    return out

def matrix(pos,q):
    # Unit quaternions in the model header and inverse bind tables are w,x,y,z.
    w,x,y,z=q/np.linalg.norm(q)
    return np.array([
        [1-2*y*y-2*z*z,2*x*y-2*z*w,2*x*z+2*y*w,pos[0]],
        [2*x*y+2*z*w,1-2*x*x-2*z*z,2*y*z-2*x*w,pos[1]],
        [2*x*z-2*y*w,2*y*z+2*x*w,1-2*x*x-2*y*y,pos[2]],
        [0,0,0,1]])

@lru_cache(None)
def resolve(name):
    return Model(name)

def clip(model,anim):
    while anim not in model.anims:
        if model.parent=='null':return {},0.
        model=resolve(model.parent)
    b=model.m
    base=model.anims[anim]
    channels={}
    for name,o,_ in model.tree(base):
        cn,nt,_,vd,nv=read(b,o+56,'5I')
        for i in range(nt):
            tag,_,rows,time,value,dims,_=read(b,cn+16*i,'I4HBB')
            if tag not in (8,20) or not rows:continue
            times=np.frombuffer(b,'<f4',rows,vd+4*time)
            if tag==20 and dims==2:
                raw=np.frombuffer(b,'<u4',rows,vd+4*value)
                x=(raw&2047)/1023.-1.
                y=((raw>>11)&2047)/1023.-1.
                z=((raw>>22)&1023)/511.-1.
                data=np.stack([np.sqrt(np.maximum(1-x*x-y*y-z*z,0.)),x,y,z],1)
            else:
                size=dims&15
                data=np.frombuffer(b,'<f4',rows*size,vd+4*value).reshape(rows,size).astype(float)
                if tag==20:data=data[:,[3,0,1,2]]
            channels[name,tag]=times,data
    return channels,read(b,base+80,'f')

def interpolate(channel,t):
    times,data=channel
    j=times.searchsorted(t)
    if j==0:return data[0]
    if j==len(times):return data[-1]
    f=(t-times[j-1])/(times[j]-times[j-1])
    a,b=data[j-1],data[j]
    if len(a)==4 and a@b<0:b=-b
    return a*(1-f)+b*f

def sample(model,channels,t,anchor=None):
    m=model.m
    root=np.eye(4) if anchor is None else anchor
    poses={None:root}
    for name,off,parent in model.nodes:
        if anchor is not None and name=='torsoupr_g':
            poses[name]=root
            continue
        pos=np.array(read(m,off+16,'3f'))
        ori=np.array(read(m,off+28,'4f'))
        if (name,8) in channels:
            pos+=interpolate(channels[name,8],t)*read(m,132,'f')
        if (name,20) in channels:ori=interpolate(channels[name,20],t)
        poses[name]=poses[parent]@matrix(pos,ori)
    return poses

def meshes(model,poses,replace=''):
    m,x=model.m,model.x
    for name,node,_ in model.nodes:
        typ=read(m,node,'H')
        h=node+80
        if not typ&32 or not m[h+313]:continue
        texture=dec(m[h+88:h+120])
        if texture=='null' or texture.startswith('w_lsabre'):continue
        if replace:texture=replace
        vert=read(m,h+304,'H')
        faces=read(m,h+12)
        if not vert or not faces:continue
        start=read(m,h+324)
        stride,mask,pos,norm,_,uv=read(m,h+252,'6I')
        def records(offset,cols=3):
            return np.ndarray((vert,cols),dtype='<f4',buffer=x,offset=start+offset,strides=(stride,4)).astype(float)
        xy=records(uv,2)
        xy[:,1]=1.-xy[:,1]
        pp=records(pos)
        nn=records(norm)
        if typ&64:
            # Convert node-local vertex coordinates via bind pose and weighted bone transforms.
            sk=h+332
            wp,ip,table,count,quat=read(m,sk+12,'5I')
            trans=read(m,sk+40)
            weights=records(wp,4)
            joints=records(ip,4).astype(int)
            assert ((weights.sum(1)>0.99)&(weights.sum(1)<1.01)).all()
            skin=np.zeros((vert,3,4))
            ids=np.array(read(m,table,'%df'%count)).astype(int)
            for k,idx in enumerate(ids):
                if idx<0:continue
                bone=model.nodes[k][0]
                inv=matrix(np.array(read(m,trans+k*12,'3f')),np.array(read(m,quat+k*16,'4f')))
                w=np.where(joints==idx,weights,0.).sum(1)
                skin+=w[:,None,None]*(poses[bone]@inv)[:3]
            pp=np.einsum('ijk,ik->ij',skin[:,:,:3],pp)+skin[:,:,3]
            nn=np.einsum('ijk,ik->ij',skin[:,:,:3],nn)
        else:
            transform=poses[name]
            pp=pp@transform[:3,:3].T+transform[:3,3]
            nn=nn@transform[:3,:3].T
        nn/=np.maximum(np.linalg.norm(nn,axis=1,keepdims=True),1e-8)
        assert read(m,h+192)==1
        ix=read(m,read(m,h+188))
        triangles=np.frombuffer(m,'<u2',faces*3,ix).astype('<u4')
        assert triangles.max()<vert
        yield texture,np.concatenate([pp,nn,xy],1),triangles

doors={'door20':20,'door48':48,'door58':58}

def saber(hand,color,z0,z1):
    # Centered on the weapon emitter. The source blade planes rely on the
    # engine's additive alpha pass. Use an emissive core in the opaque pass.
    phi=np.arange(10)*2*np.pi/10.
    circle=np.stack([np.cos(phi),np.sin(phi),phi*0],axis=1)
    nn=np.vstack([circle,circle])
    vv=nn*.019
    vv[:10,2]=z0
    vv[10:,2]=z1
    vv=vv@hand[:3,:3].T+hand[:3,3]
    nn=nn@hand[:3,:3].T
    uv=np.full((20,2),.5)
    tri=[]
    for i in range(10):
        j=(i+1)%10
        tri.extend((i,j,i+10,j,j+10,i+10))
    return 'w_lsabre'+color+'01',np.hstack([vv,nn,uv]),np.array(tri,dtype='<u4')

def actor_clip(key):
    head=None
    tex=''
    if key in npcs:
        ap=table('appearance')[npcs[key]]
        body=resolve(ap['race'])
        tex=ap['racetex']
        if ap['normalhead']:
            head=resolve(table('heads')[int(ap['normalhead'])]['head'])
        anim={'trask_run':'run','trask_attack':'b5a1','droid':'cpause1','sith':'b5a1','heavy':'b7a1','crew':'b7a1','fallen':'dead',
              'bandon':'g3g1','jedi':'c2a1','apprentice':'c2p1'}.get(key,'pause1')
        if key=='sith':tex='n_sithsoldier01'
    elif key in props:
        body=resolve(table('placeables')[props[key]]['modelname'])
        anim=''
    else:
        body=resolve(table('genericdoors')[doors[key]]['modelname'])
        anim='closed'
    channels,duration=clip(body,anim)
    def frame(t):
        poses=sample(body,channels,t)
        components=list(meshes(body,poses,tex))
        if head:
            components.extend(meshes(head,sample(head,channels,t,poses['headhook'])))
        gun={'trask_attack':'w_blstrpstl_001','sith':'w_blstrpstl_001','heavy':'w_blstrrfl_001','crew':'w_blstrrfl_001',
             'jedi':'w_lghtsbr_001','apprentice':'w_lghtsbr_006','bandon':'w_dblsbr_002'}.get(key)
        if gun:
            weapon=resolve(gun)
            hand=poses['rhand']
            components.extend(meshes(weapon,sample(weapon,{},t,hand)))
            if key in ('jedi','apprentice','bandon'):
                color='blue' if key=='jedi' else 'red'
                if key=='bandon':
                    components.append(saber(hand,color,.47,1.42))
                    components.append(saber(hand,color,-.12,-1.07))
                else:components.append(saber(hand,color,.12 if key=='jedi' else .17,1.1))
        merged={}
        for texture,verts,indices in components:
            v,i=merged.setdefault(texture,([],[]))
            i.append(indices+sum(len(k) for k in v))
            v.append(verts)
        return {tex:(np.vstack(v),np.concatenate(i)) for tex,(v,i) in merged.items()}
    return frame,duration if key in npcs and key!='fallen' else 0.

def fixed(s):return struct.pack('<32s',s.encode('ascii'))

@lru_cache(None)
def actor_files():
    keys=list(npcs)+list(props)+list(doors)
    raw=bytearray(struct.pack('<4sI',b'ACT1',len(keys)))
    files={}
    for key in keys:
        frame,duration=actor_clip(key)
        n=min(48,max(12,round(duration*(15 if key in ('jedi','apprentice','bandon','trask_run','trask_attack') else 9)))) if duration else 0
        frames=[frame(duration*i/n) for i in range(n)] if n else [frame(0.)]
        if key in npcs:
            base=min(v[:,2].min() for f in frames for v,i in f.values())
            for f in frames:
                floor=base if key=='trask_run' else min(v[:,2].min() for v,i in f.values())
                for v,i in f.values():v[:,2]-=floor
        raw.extend(fixed(key)+struct.pack('<I',len(frames[0])))
        for tex,(v,ix) in frames[0].items():
            path,off,size,typ=texture_map()[tex]
            with path.open('rb') as file:
                file.seek(off)
                files['TexturePacks/'+tex+('.tpc' if typ==3007 else '.tga')]=file.read(size)
            raw.extend(fixed(tex)+struct.pack('<IIIf',len(v),len(ix),n,duration))
            raw.extend(v.astype('<f4').tobytes())
            raw.extend(ix.astype('<u4').tobytes())
            for f in frames[:n]:
                a=f[tex][0]
                d=np.zeros((len(v),8))
                d[:,:3]=(a[:,:3]-v[:,:3])/4.
                d[:,4:7]=a[:,3:6]
                assert np.isfinite(d).all() and np.abs(d).max()<1.0001, (key,tex,np.abs(d).max())
                raw.extend(np.rint(d*32767.).astype('<i2').tobytes())
    files['Data/actors.kact']=bytes(raw)
    return files
