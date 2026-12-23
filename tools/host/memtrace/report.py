# SPDX-License-Identifier: MIT
import subprocess,sys,bisect,collections
syms=[]
for l in subprocess.run(['nm','-C',sys.argv[2]],capture_output=True,text=True).stdout.splitlines():
    p=l.split(' ',2)
    if len(p)==3 and p[0] and p[1] in 'tTW': syms.append((int(p[0],16),p[2]))
syms.sort(); A=[s[0] for s in syms]
nm=lambda a: syms[bisect.bisect_right(A,a)-1][1].split('..')[0].lstrip('?')[:30] if a else '-'
L=open(sys.argv[1]).read().splitlines(); print(L[0])
g=collections.defaultdict(lambda:[0,0])
KIND={'00010100':'GAF','52494646':'WAV','01000000':'3DO?','04000000':'COB','0a05':'PCX','00200000':'TNT','5b':'text [','3c':'text <'}
K=collections.defaultdict(lambda:[0,0])
skip=('tacrt','GameAlloc','DebugAlloc','_2','_U','Alloc')
for l in L[1:]:
    l,_,head=l.partition(' #'); f=l.split(); kind=next((v for k,v in KIND.items() if head.startswith(k)),'other:'+head[:8]); K[kind][0]+=int(f[0]); K[kind][1]+=1; c=[nm(int(x,16)) for x in f[1:]]
    k=' < '.join([x for x in c if x!='-' and not x.startswith(skip)][:3]); g[k][0]+=int(f[0]); g[k][1]+=1
for k,(b,n) in sorted(g.items(),key=lambda q:-q[1][0])[:28]: print(f"{b/1024:9.0f} KB {n:6d}  {k}")
print('by first bytes:')
for k,(b,n) in sorted(K.items(),key=lambda q:-q[1][0])[:14]: print(f'{b/1024:9.0f} KB {n:6d}  {k}')
