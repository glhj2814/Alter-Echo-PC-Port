"""Recover the script API names from default.xbe.
Name table 0x1E4E08 and code table 0x1E5980, 730 entries each. names[k] is code[k - 2]: the two
edlLibraryInstance members lead the names but trail the code, in an order not proven, so they are left out.
usage: script_api.py flat_image symbols.json seeds.csv"""
import json,re,struct,sys
B=0x10000; i=open(sys.argv[1],'rb').read(); u=lambda a:struct.unpack_from('<I',i,a-B)[0]
s=lambda a:i[a-B:i.index(b'\0',a-B)].decode('latin1')
NAMES,CODE,N=0x1e4e08,0x1e5980,730
assert u(NAMES+4*N)==N
rows=[(u(CODE+4*(k-2)),s(u(NAMES+4*k))) for k in range(2,N)]
assert all(0x11000<=a<0x166bf0 for a,_ in rows)
assert dict((n,a) for a,n in rows)['_memcpy']==0x153900 and dict((n,a) for a,n in rows)['_strncpy']==0x151eb0
STUB=0x79130   # the shipped build points every debug output function here
used={}; out=[]
for a,n in rows:
    m=re.match(r'\?(\w+)@@',n); b=m[1] if m else n; used[b]=used.get(b,0)+1
    out.append({'address':f'0x{a:08X}','name':b if used[b]==1 else f'{b}_{used[b]}','mangled':n,'source':'script API table','stubbed':a==STUB})
json.dump({'image':'default.xbe','sha256':'22d264d3efa59ddfbbbe81bd2981953251616ab481065576cb20b7a2b2aec4ae','functions':out},open(sys.argv[2],'w',newline='\n'),indent=1)
first={}
for x in out: first.setdefault(x['address'],x['name'])
seeds={int(a,16):('DebugOutputStub' if int(a,16)==STUB else n) for a,n in first.items()}
v=0
for a in range(0x1b4600,0x1b8b00,4):          # vtables in .rdata
    t=u(a)
    if 0x11000<=t<0x166bf0 and i[t-B-1] in (0x90,0xcc,0xc3) and t not in seeds: seeds[t]=''; v+=1
open(sys.argv[3],'w',newline='\n').writelines(f'{a:x},{n}\n' for a,n in sorted(seeds.items()))
print(len(out),'names',len(first),'distinct addresses',sum(x['stubbed'] for x in out),'stubbed;',v,'vtable targets')
