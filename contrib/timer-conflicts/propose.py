#!/usr/bin/env python3
# Propose which timer of each conflict to move from localhost to yavdrbox, see README
import os,sys; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__))); sys.dont_write_bytecode=True
import conflicts as k
L=k.T['localhost']; Y=k.T['yavdrbox']
chs=k.q('yavdrbox','LSTC')[0]; tps={k.combo(c.partition(' ')[2])[1] for c in chs if c.partition(' ')[2].count(':')>8}
moved=[]
for x,a in k.confl('localhost',L):
    best=[]
    for t in a:
        solv=k.ok('localhost',[o for o in a if o is not t])
        y=[o for o in Y+moved if o['s']<t['e'] and t['s']<o['e']]
        fit=not k.confl('yavdrbox',y+[t])
        best.append((solv and fit and t['tp'] in tps,t,y))
    g=[b for b in best if b[0]]
    print(x,'-> possible at yavdrbox:',[(b[1]['id'],b[1]['ch']) for b in g],'| parallel there:',[(o['id'],o['ch'],o['k']) for o in best[0][2]])
    c=min(g,key=lambda b:(b[1]['e']-b[1]['s']))[1] if g else None
    if c: moved.append(c)
new=[t for t in L if t not in moved]
print('move',[t['id'] for t in moved],'remaining conflicts: localhost',len(k.confl('localhost',new)),'yavdrbox',len(k.confl('yavdrbox',Y+moved)))
