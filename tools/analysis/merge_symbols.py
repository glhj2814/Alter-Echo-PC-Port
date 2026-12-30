"""Fill config/game.toml names xbe_symbols left at 0 from an XbSymbolDatabaseCLI dump.
usage: merge_symbols.py config/game.toml xbsym.txt flat_image sdk/runtime/xdk"""
import re,sys,glob,struct,capstone
cfg,dump,flat,rt=sys.argv[1:5]; B=0x10000; i=open(flat,'rb').read(); md=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_32); md.skipdata=True
db={n:int(a,16) for n,a in re.findall(r'(?m)^\w+?__(\w+) = 0x([0-9a-fA-F]{8})$',open(dump).read())}
db={(n[:-2] if re.search(r'_\d$',n) and n[:-2] not in db else n):a for n,a in db.items()}
src=''.join(open(f,encoding='utf8').read() for f in glob.glob(rt+'/*.cpp'))
want={n:(k,int(c)) for k,n,c in re.findall(r'HLE_(STDCALL|FASTCALL|WRAP)\((\w+), *(\d+)',src)}
def pops(a):
    for x in md.disasm(i[a-B:a-B+4000],a):
        if x.mnemonic=='ret': return int(x.op_str or '0',16)
t=open(cfg,encoding='utf8').read(); new=[]; bad=[]; diff=[]
def fix(m):
    n,v=m[1],int(m[3],0); a=db.get(n)
    if a is None and n=='D3DDevice_SetVertexShaderConstantNotInlineFast' : a=None
    if v:
        if a and a!=v: diff.append((n,hex(v),hex(a)))
        return m[0]
    if not a: return m[0]
    if n in want and want[n][0]!='WRAP' and pops(a)!=4*want[n][1]: bad.append((n,hex(a),'pops',pops(a),'want',4*want[n][1])); return m[0]
    new.append((n,hex(a),'checked' if n in want else 'no runtime arity')); return f'{m[1]}{m[2]}0x{a:06X}'
h,b=t.split('[symbols]',1); b,d=b.split('[data]',1)
if re.search(r'D3DDevice_DrawVerticesUP\s*= 0x16BA70',b):   # five arguments: the indexed call, see docs/architecture_map.md
    b=re.sub(r'(D3DDevice_DrawVerticesUP\s*= )0x16BA70',r'\g<1>0',b); b=re.sub(r'(D3DDevice_DrawIndexedVerticesUP\s*= )0(?!x)',r'\g<1>0x16BA70',b)
    d=re.sub(r'D3DDevice_DrawVerticesUP = \[.*\n','',d)
b=re.sub(r'(?m)^(\w+)(\s*= )(0x[0-9A-Fa-f]+|0)(?=\s|$)',fix,b)
have=set(re.findall(r'(?m)^(\w+)\s*=',b)); known=set(re.findall(r'#ifndef SYM_(\w+)',src))|set(want)
for n in sorted(known-have):       # names the runtime replaces that this XDK's signature file does not list
    a=db.get(n)
    if not a: continue
    if n in want and pops(a)!=4*want[n][1]: bad.append((n,hex(a),'pops',pops(a),'want',4*want[n][1])); continue
    b=b.rstrip('\n')+f'\n{n:<52} = 0x{a:06X}\n\n'; new.append((n,hex(a),'added'))
open(cfg,'w',encoding='utf8',newline='\n').write(h+'[symbols]'+b+'[data]'+d)
print('filled',len(new)); [print(' ',*x) for x in new]; print('conflicts',diff); print('refused',bad)
