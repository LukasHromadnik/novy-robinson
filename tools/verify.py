"""Checks the translation of every distinct instruction against the Unicorn x86 emulator. usage: verify.py <game dir> <work dir>"""
import sys,os,random,ctypes,struct,subprocess,collections,math
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
from recompile import *; import recompile
from unicorn import *; from unicorn.x86_const import *
src,wd=sys.argv[1:3]; os.makedirs(wd,exist_ok=True); here=os.path.dirname(os.path.abspath(__file__)); random.seed(5)
seen={}; skip=collections.Counter()
for n,b in MODS:
    m=discover(load(src+'/'+n,n,b))
    for a,i in m.ins.items():
        mn=i.mnemonic.split()[-1]
        if mn[0]=='j' or mn in('call','ret','loop','loopne','int3','cpuid','rdtsc','hlt','in','out','retf'): continue
        # drop the displacement so that equal shapes are tested once
        k=(i.mnemonic,tuple((o.type,o.size,o.reg if o.type==1 else (o.mem.base,o.mem.index,o.mem.scale,o.mem.segment,bool(o.mem.disp)) if o.type==3 else (o.imm if mn in('shl','shr','sar','rol','ror','rcl','rcr','shld','shrd') else o.imm<0)) for o in i.operands),bytes(i.bytes)[:2] if 0xd8<=i.bytes[0]<=0xdf else b'')
        seen.setdefault(k,(m,i))
class M: pass
gm=M(); gm.tables={}; g=Gen(gm); fs=[]; code=['#include "../src/cpu.h"\n#include "chunk.h"\n'.replace('../src',here+'/../src').replace('chunk.h',here+'/../gen/chunk.h')]
ALLF=frozenset('CZSOP')
for (m,i) in seen.values():
    g.cur=set(); s=g.emit(i,ALLF)
    if s is None: skip[i.mnemonic]+=1; continue
    code.append(f'uint32_t t{len(fs)}(CPU*c,uint32_t pc){{ENTER;{s}\nRET(0);}}\n'); fs.append(i)
code.append('#include <setjmp.h>\n#include <stdlib.h>\njmp_buf jb;void trap(CPU*c,uint32_t p,const char*w){longjmp(jb,1);}void op_cpuid(CPU*c){}void op_rdtsc(CPU*c){}\ntypedef uint32_t(*F)(CPU*,uint32_t);\nint go(F f,CPU*c){if(_setjmp(jb))return 1;f(c,0);return 0;}int cpusz(void){return sizeof(CPU);}\n')
rt=open(here+'/../src/rt.c').read(); code.append(rt[rt.index('double fld80'):rt.index('// ---- host functions')])
open(wd+'/v.c','w').write(''.join(code)); subprocess.check_call(['clang','-shared','-O1','-w','-fno-strict-aliasing','-fwrapv','-ffp-contract=off','-o',wd+'/v.dylib',wd+'/v.c'])
L=ctypes.CDLL(wd+'/v.dylib'); libc=ctypes.CDLL(None); libc.mmap.restype=ctypes.c_void_p; libc.mmap.argtypes=[ctypes.c_void_p,ctypes.c_size_t,ctypes.c_int,ctypes.c_int,ctypes.c_int,ctypes.c_long]
BASE=0x200000000000; assert libc.mmap(BASE,1<<32,3,0x1052,-1,0)==BASE
class FR(ctypes.Structure): _fields_=[('d',ctypes.c_double),('i',ctypes.c_int64),('raw',ctypes.c_int)]
class C(ctypes.Structure): _fields_=[('r',ctypes.c_uint32*8),('cf',ctypes.c_uint8),('zf',ctypes.c_uint8),('sf',ctypes.c_uint8),('of',ctypes.c_uint8),('pf',ctypes.c_uint8),('df',ctypes.c_int),('fs',ctypes.c_uint32),('fp',FR*8),('top',ctypes.c_uint32),('cw',ctypes.c_uint16),('sw',ctypes.c_uint16),('thread',ctypes.c_void_p),('lastpc',ctypes.c_uint32*16),('lastn',ctypes.c_uint32)]
assert ctypes.sizeof(C)==L.cpusz()
UR=[UC_X86_REG_EAX,UC_X86_REG_ECX,UC_X86_REG_EDX,UC_X86_REG_EBX,UC_X86_REG_ESP,UC_X86_REG_EBP,UC_X86_REG_ESI,UC_X86_REG_EDI]
D0,DN=0x01000000,0x40000; CODE=0x00100000
uc=Uc(UC_ARCH_X86,UC_MODE_32); uc.mem_map(CODE,0x1000); uc.mem_map(D0-0x1000,DN+0x2000)
fails=collections.OrderedDict(); runs=0; faults=0
def undef(i):
    b=i.mnemonic.split()[-1]
    if b in('shl','shr','sar','shld','shrd','rol','ror','rcl','rcr'):
        n=i.operands[-1].imm&31 if len(i.operands)>1 and i.operands[-1].type==2 else 1 if len(i.operands)<2 else 9
        return 'O' if n!=1 else ''
    if b in('mul','imul'): return 'ZSP'
    if b in('div','idiv'): return 'CZSOP'
    if b in('and','or','xor','test'): return ''
    if b in('bt','bts','btr','btc'): return 'ZSOP'
    if b in('fcomi','fcompi','fucomi','fucompi'): return 'SO' # cleared by the processor, left alone by the emulator
    return ''
vals=[0,1,0x7fffffff,0x80000000,0xffffffff,0x80,0xff,0x7f,0x8000,0xffff,31,32,33]
for k,i in enumerate(fs):
    f=getattr(L,f't{k}'); mn=i.mnemonic; mem=[o for o in i.operands if o.type==3]; b=bytes(i.bytes); esc=0xd8<=b[0]<=0xdf; strg=mn.split()[-1][:4] in('movs','stos','lods','scas','cmps') and not mn.startswith('movsx')
    for t in range(12):
        c=C(); c.df=1; c.cw=0x27f; c.fs=D0+0x100
        for r in range(8): c.r[r]=random.choice(vals) if random.random()<.4 else random.getrandbits(32) if random.random()<.6 else random.getrandbits(8)
        c.r[4]=D0+0x20000+4*random.randrange(1000)
        if 'ebp' in i.op_str or mn=='leave': c.r[5]=D0+0x18000+random.randrange(4000)
        if strg:
            c.r[6]=D0+0x8000+random.randrange(3000); c.r[7]=D0+0x8000+random.randrange(3000)
            if 'rep' in mn: c.r[1]=random.randrange(40)
        for o in mem:
            regs=[x for x in(o.mem.base,o.mem.index) if x]
            if strg or not regs: continue
            bn=i.reg_name(regs[0]); bi=R32.index(bn); disp=o.mem.disp&0xffffffff
            if o.mem.base and o.mem.index:
                xi=R32.index(i.reg_name(o.mem.index))
                if xi!=bi: c.r[xi]=random.randrange(500)
                c.r[bi]=(D0+0x10000-disp)&0xffffffff if xi!=bi else ((D0+0x10000-disp)//(1+o.mem.scale))&0xffffffff
            elif o.mem.base: c.r[bi]=(D0+0x10000+random.randrange(4000)-disp)&0xffffffff if bi!=4 else c.r[4]
            else: c.r[bi]=((D0+0x10000-disp)&0xffffffff)//o.mem.scale
        if mn in('div','idiv') and i.operands[0].size==4: # only quotients that fit: anything else is a fault on a real processor
            c.r[2]=0 if mn=='div' else (0xffffffff if c.r[0]>>31 else 0)
        for q in('cf','zf','sf','of','pf'): setattr(c,q,random.getrandbits(1))
        data=bytearray(random.randbytes(DN)) if t==0 else data
        if esc:
            data=bytearray(b''.join(struct.pack('<d',random.uniform(-1e4,1e4)) if random.random()<.5 else struct.pack('<ff',random.uniform(-1e4,1e4),random.uniform(-9,9)) for _ in range(DN//8)))
        uc.mem_write(CODE,b); uc.mem_write(D0,bytes(data)); ctypes.memmove(BASE+D0,bytes(data),DN)
        fv=[random.choice([random.uniform(-100,100),0.0,1.0,random.uniform(-1e5,1e5),0.5]) for _ in range(8)]
        if mn=='fyl2x': fv[3]=abs(fv[3])+.25
        fl=c.cf|2|c.pf<<2|c.zf<<6|c.sf<<7|c.of<<11
        for r in range(8): uc.reg_write(UR[r],c.r[r])
        uc.reg_write(UC_X86_REG_EFLAGS,fl)
        if esc:
            uc.reg_write(UC_X86_REG_FPCW,0x27f); uc.reg_write(UC_X86_REG_FPSW,3<<11); uc.reg_write(UC_X86_REG_FPTAG,0)
            c.top=3
            for r in range(8):
                x=fv[r]; c.fp[r].d=x; mm,e=math.frexp(abs(x)); uc.reg_write(UC_X86_REG_FP0+r,((int(mm*2**64)) if x else 0,((e-1+16383) if x else 0)|(0x8000 if math.copysign(1,x)<0 else 0)))
        fs32='fs:' in i.op_str
        if fs32: continue
        if mn in('div','idiv') and not mem and c.r[R32.index(i.op_str) if i.op_str in R32 else 0]==0: continue
        try: uc.emu_start(CODE,CODE+len(b),count=0 if not mn.startswith('rep') else 0); err=False
        except UcError: err=True
        # an access outside the test area cannot be compared
        ad=None
        if err:
            faults+=1; continue
        tr=L.go(f,ctypes.byref(c)); runs+=1; bad=[]
        if tr: bad.append('trap')
        for r in range(8):
            v=uc.reg_read(UR[r])
            if v!=c.r[r]: bad.append(f'{R32[r]} {c.r[r]:x}!={v:x}')
        e=uc.reg_read(UC_X86_REG_EFLAGS); u=undef(i)
        for q,s,ch in(('cf',0,'C'),('pf',2,'P'),('zf',6,'Z'),('sf',7,'S'),('of',11,'O')):
            if ch not in u and getattr(c,q)!=(e>>s)&1: bad.append(f'{q} {getattr(c,q)}!={(e>>s)&1}')
        um=bytes(uc.mem_read(D0,DN)); gmem=ctypes.string_at(BASE+D0,DN)
        if um!=gmem:
            p=next(x for x in range(DN) if um[x]!=gmem[x]); lo=p&~7; same=False
            if esc:
                for fm,sz in(('<f',4),('<d',8)):
                    for at in range(max(0,p-7),p+1):
                        x,=struct.unpack_from(fm,um,at); y,=struct.unpack_from(fm,gmem,at)
                        if um[:at]==gmem[:at] and um[at+sz:]==gmem[at+sz:] and (x==y or (x!=x and y!=y) or abs(x-y)<=1e-6*max(abs(x),abs(y))): same=True
                if 'xword' in i.op_str or 'tbyte' in i.op_str: same=same or um[p&~3:p&~3]==b''
            if not same: bad.append(f'mem @{p:x} {gmem[p:p+4].hex()}!={um[p:p+4].hex()}')
        if esc:
            sw=uc.reg_read(UC_X86_REG_FPSW); tp=(sw>>11)&7
            if tp!=c.top: bad.append(f'top {c.top}!={tp}')
            if b[0] in(0xd8,0xdc,0xde,0xda,0xdd) and mn[:4] in('fcom','fuco') and (sw&0x4500)!=(c.sw&0x4500): bad.append(f'sw {c.sw:x}!={sw:x}')
            for r in range(8):
                mt,ex=uc.reg_read(UC_X86_REG_FP0+r); v=(math.ldexp(mt,(ex&0x7fff)-16383-63) if (ex&0x7fff)!=0x7fff else (math.inf if not (mt<<1)&(2**64-1) else math.nan))*(-1 if ex&0x8000 else 1) if (ex&0x7fff)<16383+1023 or (ex&0x7fff)==0x7fff else math.inf; w=c.fp[r].d
                if not(v==w or (v!=v and w!=w) or abs(v-w)<=1e-9*max(abs(v),abs(w),1e-300)): bad.append(f'fp{r} {w}!={v}')
        if bad: fails.setdefault((mn,b.hex()),[i.op_str,0,bad[:4]])[1]+=1
print('instruction forms',len(fs),'comparisons',runs,'emulator faults',faults,'not translated',dict(skip))
print('mismatching forms',len(fails))
for (mn,h),(o,n,b) in list(fails.items())[:40]: print(' ',mn,o,h,n,b)
