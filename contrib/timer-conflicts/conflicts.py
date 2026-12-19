#!/usr/bin/env python3
# Timer conflicts of VDRs with bonded sat tuners, see README
import socket,re,datetime as D
CAB={'localhost':1,'yavdrbox':2}  # host -> number of sat cables, each with two bonded tuners
def q(h,*cmds):
    c=socket.create_connection((h,6419),10); f=c.makefile('rb'); out=[]
    def r():
        o=[]
        while True:
            l=f.readline().decode('utf-8','replace').rstrip('\r\n'); o.append(l[4:])
            if l[3:4]!='-': return o
    r()
    for x in cmds: c.sendall((x+'\r\n').encode()); out.append(r())
    c.sendall(b'QUIT\r\n'); return out
def combo(ch): # (source, transponder, polarization + band)
    p=ch.split(':'); src=p[3]
    if src[0]!='S': return src,(src,p[0]),None
    fr=int(p[1]); fr=fr//1000 if fr>100000 else fr; pol=re.search('[HVLR]',p[2]).group(0)
    return src,(src,fr,pol,p[10],p[11]),pol+('high' if fr>=11700 else 'low')
T={}
for h in CAB:
    ts,chs=q(h,'LSTT','LSTC'); C={}
    for l in chs:
        n,_,d=l.partition(' '); C[n]=d
    T[h]=[]
    for l in ts:
        i,_,t=l.partition(' '); p=t.split(':',8)
        if not int(p[0])&1: continue
        try: d=D.datetime.strptime(p[2],'%Y-%m-%d')
        except ValueError: print('ignored, weekday timer',h,l[:90]); continue
        s=d+D.timedelta(hours=int(p[3][:2]),minutes=int(p[3][2:])); e=d+D.timedelta(hours=int(p[4][:2]),minutes=int(p[4][2:]))
        if e<=s: e+=D.timedelta(days=1)
        src,tp,k=combo(C[p[1]]); m=re.search(r'<timerid>(\d+)',t)
        T[h].append(dict(id=m and m.group(1),s=s,e=e,ch=C[p[1]].split(':')[0].split(';')[0],prio=int(p[5]),name=p[7],src=src,tp=tp,k=k))
def ok(h,a):
    by={}
    for t in a:
        if t['k']: by.setdefault(t['k'],set()).add(t['tp'])
    ip={t['tp'] for t in a if not t['k']}
    return sum((len(v)+1)//2 for v in by.values())<=CAB[h] and len(ip)<=1
def confl(h,ts):
    out=[]; pts=sorted({t['s'] for t in ts})
    for x in pts:
        a=[t for t in ts if t['s']<=x<t['e']]
        if not ok(h,a): out.append((x,a))
    return out
if __name__=='__main__':
    for h in CAB:
        print('##',h,len(T[h]),'active timers until',max(t['e'] for t in T[h]))
        for x,a in confl(h,T[h]):
            print(' CONFLICT',x)
            for t in a: print('   ',t['id'],t['s'].strftime('%d.%m. %H:%M'),'-',t['e'].strftime('%H:%M'),t['ch'],t['k'],t['tp'][1:2],'prio',t['prio'],t['name'][:75])
