# SPDX-License-Identifier: GPL-3.0-or-later
"""Inspect GFF resource graphs in an extracted PC game and build personal campaign data."""
from readk import game,dec,entries,getref
import struct
from functools import lru_cache

def u32(b,o): return struct.unpack_from('<I',b,o)[0]
def text(b): return b.decode('cp1252','replace').strip('\0')
tlk=(game/'dialog.tlk').read_bytes()
def talk(n):
    if n>=u32(tlk,12) or n<0:return ''
    p=20+n*40
    i=u32(tlk,16)+u32(tlk,p+28)
    return text(tlk[i:i+u32(tlk,p+32)])
def wavref(n):
    if n>=u32(tlk,12) or n<0:return ''
    p=20+n*40
    return dec(tlk[p+4:p+20])
def gff(b):
    assert b[4:8] in (b'V3.2',b'V3.3'),b[:8]
    s,ns,f,nf,l,nl,d,nd,fi,nfi,li,nli=struct.unpack_from('<12I',b,8)
    def node(i):
        t,o,n=struct.unpack_from('<3I',b,s+12*i)
        r={}
        for k in range(n):
            j=o if n==1 else u32(b,fi+o+k*4)
            ix=f+j*12
            tp,x,v=struct.unpack_from('<III',b,ix)
            name=dec(b[l+x*16:l+x*16+16])
            off=d+v
            if tp<10:
                a=struct.unpack_from('<'+'BbHhIiQqfd'[tp],b,off if tp in (6,7,9) else ix+8)[0]
            elif tp==10:a=text(b[off+4:off+4+u32(b,off)])
            elif tp==11:a=text(b[off+1:off+1+b[off]]).lower()
            elif tp==12:
                ref=u32(b,off+4)
                a=talk(ref)
                if ref==0xffffffff and u32(b,off+8)>0:
                    a=text(b[off+20:off+20+u32(b,off+16)])
                if name=='text': r['_ref']=ref
            elif tp==13:a=b[off+4:off+4+u32(b,off)]
            elif tp==14:a=node(v)
            elif tp==15:a=[node(u32(b,li+v+4+j*4)) for j in range(u32(b,li+v))]
            elif tp==16:a=struct.unpack_from('<4f',b,off)
            elif tp==17:a=struct.unpack_from('<3f',b,off)
            else: raise ValueError(tp)
            r[name]=a
        return r
    return node(0)
def rim(path):
    b=path.read_bytes()
    assert b[:8]==b'RIM V1.0'
    n,o=struct.unpack_from('<II',b,12)
    for i in range(n):
        nm,tp,idx,of,ln=struct.unpack_from('<16sIIII',b,o+i*32)
        yield (dec(nm),tp),b[of:of+ln]
class Module:
    def __init__(self,name):
        self.name=name
        self.res={}
        for extra in ('','_s'):
            self.res.update(rim(game/'modules'/(name+extra+'.rim')))
        self.git=self.get(next(k for k,t in self.res if t==2023),2023)
        self.ifo=self.get('module',2014)
    @lru_cache(None)
    def get(self,key,typ):
        key=key.lower()
        if (key,typ) in self.res: return gff(self.res[key,typ])
        if (key,typ) in entries: return gff(getref(key,typ))
        return {}
A,B=[Module('end_m01a'+x) for x in 'ab']

import math, re, collections
from pathlib import Path

C=Module('tar_m02af')
creatures={6:'carth',28:'sith',30:'jedi',41:'apprentice',44:'heavy',57:'astro',
           66:'droid',184:'bandon',355:'crew',378:'trask'}
props={169:'workbench',5:'cot',39:'chest',3:'backpack',72:'box',74:'parts',89:'body',23:'panel'}
voices={f.stem.lower() for f in (game/'streamwaves').rglob('*') if f.suffix.lower()=='.wav'}
def voice(p):
    return next((v for v in (p['sound'],p['vo_resref'],wavref(p['_ref'])) if v in voices),'')
def clean(s):
    # The portable dialogue bank uses a printable ASCII subset.
    s=s.translate(str.maketrans({'“':'"','”':'"','’':"'",'…':'...','–':'-','—':'-'}))
    return ' '.join(s.split()).encode('ascii','replace').decode()
def build():
    rows=[]
    def emit(*cells): rows.append('\t'.join(clean(str(c)) for c in cells))
    emit('K1S1')
    items={}
    def item(m,r):
        v=m.get(r,2025)
        assert v and v['localizedname'],(r,v)
        items[r]=v['localizedname']
        return v.get('stacksize',1)
    for r in ['g_w_blstrrfl001','g_i_adrnaline003','g_w_blstrpstl001','g_i_adrnaline002',
              'g_i_implant101','g_i_secspike01','g_i_progspike01','g_i_belt010']:
        item(A,r)
    def obj(m,id,kind,x,typ):
        r=x['templateresref']
        info=m.get(r,typ)
        pos=[x.get(a,x.get(a+'position')) for a in 'xyz']
        yaw=math.atan2(x['xorientation'],x['yorientation']) if 'xorientation' in x and kind!='trigger' else 0.
        if 'bearing' in x:yaw=math.remainder(math.pi-x['bearing'],math.tau)
        tag=x.get('tag',info.get('tag','')).lower()
        name=info.get('firstname') or info.get('locname') or info.get('localizedname') or x.get('localizedname') or tag
        app=info.get('appearance_type',info.get('generictype',info.get('appearance',0)))
        model=''
        if kind in ('creature','reinforcement'): model=creatures[app]
        if kind=='door':model='door'+str(app)
        if kind=='placeable': model=props.get(app,'')
        hp=info.get('currenthitpoints',info.get('currenthp',0))
        emit('O',id,kind,tag,r,name,model,info.get('conversation',''),x.get('linkedtomodule',''),
             *(format(a,'.6f') for a in [*pos,yaw]),hp,app,info.get('locked',0),info.get('scriptonenter',info.get('onopen','')))
        loot=collections.Counter()
        for entry in info.get('itemlist',[]):
            if kind!='placeable' and not entry.get('dropable'):continue
            ri=entry['inventoryres']
            loot[ri]+=item(m,ri)
        for ri,n in sorted(loot.items()):emit('I',id,ri,n)
        for pt in x.get('geometry',[]):
            emit('P',id,*(format(t+pt['point'+a],'.6f') for a,t in zip('xyz',pos)))
    for m in [A,B,C]:
        for field,kind,tp in [('creature list','creature',2027),('door list','door',2042),('placeable list','placeable',2044),
                              ('triggerlist','trigger',2032),('waypointlist','waypoint',0)]:
            for i,x in enumerate(m.git[field]):
                obj(m,('c' if m is C else m.name[-1])+kind[0]+str(i),kind,x,tp)
    # Scripted troopers are absent from the GIT list. Their UTC templates enter
    # at the named waypoints referenced in the encounter scripts.
    points={x['tag'].lower():x for x in A.git['waypointlist']}
    for i in range(1,7):
        r='end_reinforce'+str(i) if i<=4 else 'end_bridgesith'+str(i-4)
        tag='wp_'+r+('_1' if i<=4 else '')
        x=dict(points[tag],templateresref=r)
        del x['tag']
        obj(A,'ar'+str(i),'reinforcement',x,2027)
    for ri,name in sorted(items.items()):emit('T',ri,name)
    # Retain text and the actual DLG graph. Drop cinematic wait nodes,
    # unsupported camera pages and mouse-only tutorials from playable links.
    def export(m,key):
        graph=m.get(key,2029)
        ents=graph['entrylist']
        replies=graph['replylist']
        def resolve(j):
            seen=set()
            while j>=0 and not ents[j]['text'].strip():
                assert j not in seen
                seen.add(j)
                if not ents[j]['replieslist']: return -1
                lst=replies[ents[j]['replieslist'][0]['index']]['entrieslist']
                j=lst[0]['index'] if lst else -1
            return j
        for i,en in enumerate(ents):
            if not en['text'].strip(): continue
            speaker='System'
            if key in ('end_trask01','end_cut01','end_cut04','end_room3') or en.get('speaker')=='end_trask':speaker='Trask'
            if key in ('end_carth001','tar02_carth022') or en.get('speaker','').lower()=='carth':speaker='Carth'
            if key=='end_pod':speaker='Escape Pod'
            if key=='end_damagedroid':speaker='Combat Droid'
            if key in ('end_securitycomp','end_comp01'):speaker='Security Panel'
            emit('D',key,i,speaker,voice(en),en['script'],en['text'])
            for link in en['replieslist']:
                j=link['index']
                if key=='end_trask01' and j in (21,23,39,41,46,56,65,91):continue
                if key=='end_levelup' and j==0:continue
                if key=='end_securitycomp' and j==9:continue
                if key=='end_carth001' and j==9:continue
                rp=replies[j]
                txt=re.sub(r'\s*\[Left-click[^\]]+\]','',rp['text']).strip()
                choices=[]
                for e in rp['entrieslist']:
                    cond=e['active']
                    if cond=='k_pend_carth14':continue # stealth controls unavailable
                    if cond not in ('k_con_issoldier','k_con_isscout','k_con_com42','k_con_com32','k_con_comhack','k_con_comver45'):cond=''
                    choices.append((cond or '*',resolve(e['index'])))
                # Drop "open your electronic journal" until the matching view is present.
                if key=='end_trask01' and j==45:choices=[]
                if key=='tar02_carth022' and j==1:choices=[('*',12)]
                if key=='end_damagedroid' and j==0:choices=[('patrol',1),('*',2)]
                if not choices:choices=[('*',-1)]
                visibility={'k_con_comver44':'unshielded','k_con_comver45':'unassigned'}.get(link['active'],'')
                emit('R',key,i,visibility,rp['script'],','.join(f'{c}:{to}' for c,to in choices),txt)
    for m in A,B:
        for k,t in sorted(m.res):
            if t==2029:export(m,k)
    export(C,'tar02_carth022')
    emit('END')
    return '\n'.join(rows)+'\n'
