"""Translates the game's x86 code to C. usage: recompile.py <game dir> <out dir>"""
import sys,os,struct
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
from discover import *
R32=['eax','ecx','edx','ebx','esp','ebp','esi','edi']; R16=['ax','cx','dx','bx','sp','bp','si','di']; R8=['al','cl','dl','bl','ah','ch','dh','bh']
CC={'o':('of','O'),'no':('!of','O'),'b':('cf','C'),'ae':('!cf','C'),'e':('zf','Z'),'ne':('!zf','Z'),'be':('(cf|zf)','CZ'),'a':('!(cf|zf)','CZ'),
    's':('sf','S'),'ns':('!sf','S'),'p':('pf','P'),'np':('!pf','P'),'l':('(sf!=of)','SO'),'ge':('(sf==of)','SO'),'le':('(zf|(sf!=of))','ZSO'),'g':('(!zf&(sf==of))','ZSO')}
ALL=frozenset('CZSOP')
U={1:'uint8_t',2:'uint16_t',4:'uint32_t'}; S={1:'int8_t',2:'int16_t',4:'int32_t'}
class Gen:
    def __init__(g,m): g.m=m; g.unk={}
    def rn(g,o,i): return i.reg_name(o)
    def ea(g,i,o):
        x=o.mem; p=[]
        if x.base: p.append(i.reg_name(x.base))
        if x.index: p.append(f'{i.reg_name(x.index)}*{x.scale}')
        if x.disp or not p: p.append(f'0x{x.disp&0xffffffff:x}u')
        if x.segment==X.X86_REG_FS: p.append('c->fs')
        return '+'.join(p)
    def rreg(g,n):
        if n in R32: return n
        if n in R16: return f'(uint16_t){R32[R16.index(n)]}'
        k=R8.index(n); return f'(uint8_t){R32[k]}' if k<4 else f'(uint8_t)({R32[k-4]}>>8)'
    def wreg(g,n,v):
        if n in R32: return f'{n}={v};'
        if n in R16: r=R32[R16.index(n)]; return f'{r}=({r}&0xffff0000u)|(uint16_t)({v});'
        k=R8.index(n)
        if k<4: r=R32[k]; return f'{r}=({r}&0xffffff00u)|(uint8_t)({v});'
        r=R32[k-4]; return f'{r}=({r}&0xffff00ffu)|((uint32_t)(uint8_t)({v})<<8);'
    def rd(g,i,o,addr=None):
        if o.type==X.X86_OP_REG: return g.rreg(i.reg_name(o.reg))
        if o.type==X.X86_OP_IMM: return f'0x{o.imm&((1<<(8*o.size))-1):x}u'
        return f'M{o.size*8}({addr or g.ea(i,o)})'
    def wr(g,i,o,v,addr=None):
        if o.type==X.X86_OP_REG: return g.wreg(i.reg_name(o.reg),v)
        return f'M{o.size*8}({addr or g.ea(i,o)})={v};'
    # ---- flag use/def
    def fl(g,i):
        """(uses, defs) of the arithmetic flags"""
        mn=i.mnemonic; b=mn.split()[-1]; op=i.operands
        E=frozenset()
        if mn in('call','ret','retf','int3'): return ALL,E
        if mn=='jmp': return (E if op[0].type==X.X86_OP_IMM else ALL),E
        if mn in('jecxz','loop'): return E,E
        if mn[0]=='j': return frozenset(CC[mn[1:]][1]),E
        if mn.startswith('set'): return frozenset(CC[mn[3:]][1]),E
        if mn.startswith('cmov'): return frozenset(CC[mn[4:]][1]),E
        if mn.startswith('fcmov'): return ALL,E
        if b in('add','sub','cmp','neg','test','and','or','xor'): return E,ALL
        if b in('adc','sbb'): return frozenset('C'),ALL
        if b in('inc','dec'): return E,ALL-{'C'}
        if b in('imul','mul'): return E,ALL
        if b in('shl','shr','sar','shld','shrd'):
            if op[-1].type==X.X86_OP_IMM and op[-1].imm&31: return E,ALL
            return ALL,ALL
        if b in('rol','ror','rcl','rcr'): return ALL,frozenset('CO')
        if b in('bt','bts','btr','btc'): return E,frozenset('C')
        if b=='sahf': return E,frozenset('CZSP')
        if b=='lahf' or b.startswith('pushf'): return ALL,E
        if b.startswith('popf') : return E,ALL
        if b in('fcomi','fcomip','fucomi','fucomip','fcompi','fucompi'): return E,ALL
        if mn.startswith('rep') and b[:4] in('cmps','scas'): return ALL,ALL   # unchanged when ecx is 0
        if b[:4] in('cmps','scas'): return E,ALL
        if b in('clc','stc','cmc'): return frozenset('C'),frozenset('C')
        return E,E
    def zsp(g,v,sz,live):
        s=''
        if 'Z' in live: s+=f'zf=({v})==0;'
        if 'S' in live: s+=f'sf=({v})>>{sz*8-1};'
        if 'P' in live: s+=f'pf=parity({v});'
        return s
    def goto(g,a):
        return f'goto L{a:x};' if a in g.cur else f'RET(0x{a:x}u);'
    def x87(g,i):
        b=bytes(i.bytes)
        while b[0] in(0x64,0x9b,0x66): b=b[1:]
        op,mr=b[0],b[1]; reg=(mr>>3)&7; n=mr&7
        ar=['a+b','a*b',None,None,'a-b','b-a','a/b','b/a']
        if mr<0xc0:
            a=g.ea(i,[o for o in i.operands if o.type==X.X86_OP_MEM][0])
            if op in(0xd8,0xdc,0xda,0xde):
                v={0xd8:f'(double)MF32({a})',0xdc:f'MF64({a})',0xda:f'(double)(int32_t)M32({a})',0xde:f'(double)(int16_t)M16({a})'}[op]
                if reg in(2,3): return f'fcmp(c,ST(0).d,{v});'+('fpop(c);' if reg==3 else '')
                return f'{{double a=ST(0).d,b={v};fset(c,0,{ar[reg]});}}'
            t={(0xd9,0):f'fpush(c,MF32({a}));',(0xd9,2):f'MF32({a})=(float)ST(0).d;',(0xd9,3):f'MF32({a})=(float)ST(0).d;fpop(c);',(0xd9,5):f'c->cw=M16({a});',(0xd9,7):f'M16({a})=c->cw;',
               (0xdb,0):f'fpushi(c,(int32_t)M32({a}));',(0xdb,2):f'M32({a})=(uint32_t)fint(c,32);',(0xdb,3):f'M32({a})=(uint32_t)fint(c,32);fpop(c);',(0xdb,5):f'fpush(c,fld80({a}));',(0xdb,7):f'fst80({a},ST(0).d);fpop(c);',
               (0xdd,0):f'fpush(c,MF64({a}));',(0xdd,2):f'MF64({a})=ST(0).d;',(0xdd,3):f'MF64({a})=ST(0).d;fpop(c);',(0xdd,7):f'M16({a})=fsw(c);',
               (0xdf,0):f'fpushi(c,(int16_t)M16({a}));',(0xdf,2):f'M16({a})=(uint16_t)fint(c,16);',(0xdf,3):f'M16({a})=(uint16_t)fint(c,16);fpop(c);',(0xdf,5):f'fpushi(c,(int64_t)M64({a}));',(0xdf,7):f'M64({a})=(uint64_t)fint(c,64);fpop(c);'}
            return t.get((op,reg))
        if op==0xd8:
            if reg in(2,3): return f'fcmp(c,ST(0).d,ST({n}).d);'+('fpop(c);' if reg==3 else '')
            return f'{{double a=ST(0).d,b=ST({n}).d;fset(c,0,{ar[reg]});}}'
        if op in(0xdc,0xde):
            if mr==0xd9 and op==0xde: return 'fcmp(c,ST(0).d,ST(1).d);fpop(c);fpop(c);'
            if reg in(2,3): return None
            return f'{{double b=ST(0).d,a=ST({n}).d;fset(c,{n},{["a+b","a*b",0,0,"b-a","a-b","b/a","a/b"][reg]});'+('fpop(c);' if op==0xde else '')+'}'
        if op in(0xda,0xdb) and reg<4:
            k=['cf','zf','(cf|zf)','pf'][reg]; k='!'+k if op==0xdb else k
            return f'if({k})ST(0)=ST({n});'
        if op==0xda and mr==0xe9: return 'fcmp(c,ST(0).d,ST(1).d);fpop(c);fpop(c);'
        if op==0xdb:
            if mr==0xe2: return 'c->sw&=0x7f00;'
            if mr==0xe3: return 'c->cw=0x37f;c->sw=0;c->top=0;'
        if (op==0xdb or op==0xdf) and reg in(5,6):
            return f'{{double a=ST(0).d,b=ST({n}).d;int u=(a!=a)||(b!=b);cf=u||a<b;zf=u||a==b;pf=u;of=0;sf=0;}}'+('fpop(c);' if op==0xdf else '')
        if op==0xdf and mr==0xe0: return g.wreg('ax','fsw(c)')
        if op==0xdd:
            if reg==0: return ';'
            if reg==2: return f'ST({n})=ST(0);'
            if reg==3: return f'ST({n})=ST(0);fpop(c);'
            if reg==4: return f'fcmp(c,ST(0).d,ST({n}).d);'
            if reg==5: return f'fcmp(c,ST(0).d,ST({n}).d);fpop(c);'
        if op==0xd9:
            if reg==0: return f'fpushr(c,ST({n}));'
            if reg==1: return f'{{FReg t=ST(0);ST(0)=ST({n});ST({n})=t;}}'
            return {0xd0:';',0xe0:'fset(c,0,-ST(0).d);',0xe1:'fset(c,0,fabs(ST(0).d));',0xe4:'fcmp(c,ST(0).d,0.0);',0xe5:'fxam(c);',0xe8:'fpush(c,1.0);',0xe9:'fpush(c,3.3219280948873626);',0xea:'fpush(c,1.4426950408889634);',
                0xeb:'fpush(c,3.141592653589793);',0xec:'fpush(c,0.3010299956639812);',0xed:'fpush(c,0.6931471805599453);',0xee:'fpush(c,0.0);',0xf0:'fset(c,0,exp2(ST(0).d)-1.0);',
                0xf1:'fset(c,1,ST(1).d*log2(ST(0).d));fpop(c);',0xf2:'fset(c,0,tan(ST(0).d));fpush(c,1.0);c->sw&=~0x400;',0xf3:'fset(c,1,atan2(ST(1).d,ST(0).d));fpop(c);',0xf5:'fprem(c,1);',0xf8:'fprem(c,0);',
                0xf9:'fset(c,1,ST(1).d*log1p(ST(0).d)*1.4426950408889634);fpop(c);',0xfa:'fset(c,0,sqrt(ST(0).d));',0xfb:'{double a=ST(0).d;fset(c,0,sin(a));fpush(c,cos(a));c->sw&=~0x400;}',0xfc:'fset(c,0,fround(c,ST(0).d));',
                0xfd:'fset(c,0,ST(0).d*exp2(trunc(ST(1).d)));',0xfe:'fset(c,0,sin(ST(0).d));c->sw&=~0x400;',0xff:'fset(c,0,cos(ST(0).d));c->sw&=~0x400;'}.get(mr)
        return None
    def emit(g,i,live):
        mn=i.mnemonic; op=list(i.operands); a=i.address; nxt=a+i.size
        w=mn.split(); b=w[-1]; rep=(2 if 'repne' in w[0] else 1) if w[0].startswith('rep') else 0
        T=lambda sz:U[sz]
        if b in('nop','wait','prefetcht0','prefetchw','emms','femms'): return ';'
        fb=bytes(i.bytes)
        while fb[0] in(0x64,0x66,0xf0,0x9b) and len(fb)>1: fb=fb[1:]
        if 0xd8<=fb[0]<=0xdf: return g.x87(i)
        if b=='mov':
            if any(o.type==X.X86_OP_REG and i.reg_name(o.reg) not in R32+R16+R8 for o in op): return None
            return g.wr(i,op[0],g.rd(i,op[1]))
        if b=='lea': return g.wr(i,op[0],g.ea(i,op[1]))
        if b in('push','pushal','pop','popal'):
            if b=='push':
                if op[0].size not in(4,) and op[0].type!=X.X86_OP_IMM: return None
                v=f'0x{op[0].imm&0xffffffff:x}u' if op[0].type==X.X86_OP_IMM else g.rd(i,op[0])
                return f'{{uint32_t t={v};esp-=4;M32(esp)=t;}}'
            if b=='pop':
                if op[0].size!=4: return None
                if op[0].type==X.X86_OP_REG: return f'{{uint32_t t=M32(esp);esp+=4;{i.reg_name(op[0].reg)}=t;}}'
                return f'{{uint32_t t=M32(esp);esp+=4;{g.wr(i,op[0],"t")}}}'
            if b=='pushal': return '{uint32_t t=esp;'+''.join(f'M32(t-{4*(k+1)})={r if r!="esp" else "t"};' for k,r in enumerate(R32))+'esp=t-32;}'
            return '{uint32_t t=esp;'+''.join(f'{r}=M32(t+{4*(7-k)});' for k,r in enumerate(R32) if r!='esp')+'esp=t+32;}'
        if b=='leave': return 'esp=ebp;ebp=M32(esp);esp+=4;'
        if b=='call':
            t=f'0x{op[0].imm&0xffffffff:x}u' if op[0].type==X.X86_OP_IMM else g.rd(i,op[0])
            return f'{{uint32_t t={t};esp-=4;M32(esp)=0x{nxt:x}u;RET(t);}}'
        if b=='ret': return f'{{uint32_t t=M32(esp);esp+={4+(op[0].imm if op else 0)};RET(t);}}'
        if b=='jmp':
            if op[0].type==X.X86_OP_IMM: return g.goto(op[0].imm&0xffffffff)
            if a in g.m.tables and g.m.tables[a][1]:
                l=sorted(set(g.m.tables[a][1])); return f'{{uint32_t t={g.rd(i,op[0])};switch(t){{'+''.join(f'case 0x{x:x}u:{g.goto(x)}' for x in l if x in g.cur)+'default:RET(t);}}'
            return f'RET({g.rd(i,op[0])});'
        if b=='jecxz': return f'if(!ecx){{{g.goto(op[0].imm&0xffffffff)}}}'
        if b=='loop': return f'if(--ecx){{{g.goto(op[0].imm&0xffffffff)}}}'
        if b[0]=='j': return f'if({CC[b[1:]][0]}){{{g.goto(op[0].imm&0xffffffff)}}}'
        if b.startswith('set'): return g.wr(i,op[0],CC[b[3:]][0])
        if b.startswith('cmov'): return f'if({CC[b[4:]][0]}){{{g.wr(i,op[0],g.rd(i,op[1]))}}}'
        if b in('movzx','movsx'): 
            v=g.rd(i,op[1]); return g.wr(i,op[0],f'({T(op[0].size)})({S[op[1].size]})({v})' if b=='movsx' else f'({T(op[0].size)})({v})')
        str4={'movs':'s_movs','stos':'s_stos','lods':'s_lods','scas':'s_scas','cmps':'s_cmps'}
        if b[:4] in str4 and len(b)==5 and fb[-1] in(0xa4,0xa5,0xa6,0xa7,0xaa,0xab,0xac,0xad,0xae,0xaf) :
            n={'b':1,'w':2,'d':4}[b[4]]; k=b[:4]
            f=k in('scas','cmps')
            return 'SAVE;'+('SAVEF;' if f else '')+f'{str4[k]}(c,{n},{rep});LOAD;'+('LOADF;' if f else '')
        if b=='cld': return 'c->df=1;'
        if b=='std': return 'c->df=-1;'
        if b=='cdq': return 'edx=(uint32_t)((int32_t)eax>>31);'
        if b=='cwde': return 'eax=(uint32_t)(int32_t)(int16_t)eax;'
        if b=='sahf': return 'cf=(eax>>8)&1;pf=(eax>>10)&1;zf=(eax>>14)&1;sf=(eax>>15)&1;'
        if b=='lahf': return g.wreg('ah','(uint8_t)(cf|2|(pf<<2)|(zf<<6)|(sf<<7))')
        if b=='cpuid': return 'SAVE;op_cpuid(c);LOAD;'
        if b=='rdtsc': return 'SAVE;op_rdtsc(c);LOAD;'
        if b=='clc': return 'cf=0;'
        if b=='stc': return 'cf=1;'
        if b=='int3': return f'SAVE;trap(c,0x{a:x}u,"int3");'
        if not op or any(o.type==X.X86_OP_REG and i.reg_name(o.reg) not in R32+R16+R8 for o in op): return None
        sz=op[0].size
        if sz not in U: return None
        # read-modify-write: evaluate the address once
        pre='';ad=None
        if op[0].type==X.X86_OP_MEM: pre=f'uint32_t p={g.ea(i,op[0])};'; ad='p'
        t=T(sz); hi=sz*8-1; x=g.rd(i,op[0],ad)
        if b=='xchg':
            pre2=''; o1=op[1]
            if o1.type==X.X86_OP_MEM: op=[op[1],op[0]]; pre=f'uint32_t p={g.ea(i,op[0])};'; ad='p'; x=g.rd(i,op[0],ad)
            return f'{{{pre}{t} a={x},b={g.rd(i,op[1])};{g.wr(i,op[0],"b",ad)}{g.wr(i,op[1],"a")}}}'
        if b in('add','sub','cmp','adc','sbb','and','or','xor','test'):
            y=g.rd(i,op[1])
            if op[1].type==X.X86_OP_IMM: y=f'0x{op[1].imm&((1<<(8*sz))-1):x}u'
            s=f'{{{pre}{t} a={x},b=({t})({y});'
            if b=='add':
                s+=f'{t} r=a+b;'
                if 'C' in live: s+='cf=r<a;'
                if 'O' in live: s+=f'of=({t})((a^r)&(b^r))>>{hi};'
            elif b in('sub','cmp'):
                s+=f'{t} r=a-b;'
                if 'C' in live: s+='cf=a<b;'
                if 'O' in live: s+=f'of=({t})((a^b)&(a^r))>>{hi};'
            elif b=='adc':
                s+=f'uint64_t q=(uint64_t)a+b+cf;{t} r=({t})q;'
                if 'C' in live: s+=f'cf=(q>>{sz*8})&1;'
                if 'O' in live: s+=f'of=({t})((a^r)&(b^r))>>{hi};'
            elif b=='sbb':
                s+=f'uint64_t q=(uint64_t)a-b-cf;{t} r=({t})q;'
                if 'C' in live: s+=f'cf=(q>>{sz*8})&1;'
                if 'O' in live: s+=f'of=({t})((a^b)&(a^r))>>{hi};'
            else:
                s+=f'{t} r=a{dict(zip(["and","or","xor","test"],"&|^&"))[b]}b;'
                if 'C' in live: s+='cf=0;'
                if 'O' in live: s+='of=0;'
            s+=g.zsp('r',sz,live)
            if b not in('cmp','test'): s+=g.wr(i,op[0],'r',ad)
            return s+'}'
        if b in('inc','dec'):
            s=f'{{{pre}{t} r={x}{"+" if b=="inc" else "-"}1;'
            if 'O' in live: s+=f'of=r==({t})0x{(1<<hi) if b=="inc" else (1<<hi)-1:x}u;'
            return s+g.zsp('r',sz,live)+g.wr(i,op[0],'r',ad)+'}'
        if b=='neg':
            s=f'{{{pre}{t} a={x},r=({t})(0-a);'
            if 'C' in live: s+='cf=a!=0;'
            if 'O' in live: s+=f'of=a==({t})0x{1<<hi:x}u;'
            return s+g.zsp('r',sz,live)+g.wr(i,op[0],'r',ad)+'}'
        if b=='not': return f'{{{pre}{t} r=({t})~{x};{g.wr(i,op[0],"r",ad)}}}'
        if b=='imul' and len(op)>1:
            y,z=(op[0],op[1]) if len(op)==2 else (op[1],op[2])
            zz=g.rd(i,z) if z.type!=X.X86_OP_IMM else f'0x{z.imm&((1<<(8*sz))-1):x}u'
            s=f'{{int64_t q=(int64_t)({S[sz]})({g.rd(i,y)})*({S[sz]})({zz});{t} r=({t})q;'
            if live&{'C','O'}: s+=f'cf=of=q!=({S[sz]})r;'
            return s+g.zsp('r',sz,live)+g.wr(i,op[0],'r')+'}'
        if b in('mul','imul','div','idiv'): x=g.rd(i,op[0])
        if b in('mul','imul'):
            if sz==4:
                s=f'{{uint64_t q=(uint64_t)eax*{x};' if b=='mul' else f'{{uint64_t q=(uint64_t)((int64_t)(int32_t)eax*(int32_t)({x}));'
                if live&{'C','O'}: s+='cf=of=(q>>32)!=0;' if b=='mul' else 'cf=of=(int64_t)q!=(int32_t)q;'
                return s+'eax=(uint32_t)q;edx=(uint32_t)(q>>32);}'
            if sz==2:
                s=f'{{uint32_t q=(uint32_t)(uint16_t)eax*{x};' if b=='mul' else f'{{uint32_t q=(uint32_t)((int32_t)(int16_t)eax*(int16_t)({x}));'
                if live&{'C','O'}: s+='cf=of=(q>>16)!=0;' if b=='mul' else 'cf=of=(int32_t)q!=(int16_t)q;'
                return s+g.wreg('ax','q')+g.wreg('dx','q>>16')+'}'
            s=f'{{uint32_t q=(uint32_t)(uint8_t)eax*{x};' if b=='mul' else f'{{uint32_t q=(uint32_t)((int32_t)(int8_t)eax*(int8_t)({x}));'
            if live&{'C','O'}: s+='cf=of=(uint8_t)(q>>8)!=0;' if b=='mul' else 'cf=of=(int32_t)q!=(int8_t)q;'
            return s+g.wreg('ax','q')+'}'
        if b in('div','idiv'):
            z=f'if(!d){{SAVE;trap(c,0x{a:x}u,"division by zero");}}'
            if sz==4:
                if b=='div': return f'{{uint32_t d={x};{z}uint64_t n=((uint64_t)edx<<32)|eax;eax=(uint32_t)(n/d);edx=(uint32_t)(n%d);}}'
                return f'{{int32_t d=(int32_t)({x});{z}int64_t n=(int64_t)(((uint64_t)edx<<32)|eax);if(d==-1){{eax=(uint32_t)-n;edx=0;}}else{{eax=(uint32_t)(n/d);edx=(uint32_t)(n%d);}}}}'
            if sz==2:
                if b=='div': return f'{{uint32_t d={x};{z}uint32_t n=((edx&0xffff)<<16)|(eax&0xffff);{g.wreg("ax","n/d")}{g.wreg("dx","n%d")}}}'
                return f'{{int32_t d=(int16_t)({x});{z}int32_t n=(int32_t)(((edx&0xffff)<<16)|(eax&0xffff));int64_t N=n;{g.wreg("ax","N/d")}{g.wreg("dx","N%d")}}}'
            if b=='div': return f'{{uint32_t d={x};{z}uint32_t n=eax&0xffff;{g.wreg("ax","(uint8_t)(n/d)|((uint8_t)(n%d)<<8)")}}}'
            return f'{{int32_t d=(int8_t)({x});{z}int32_t n=(int16_t)eax;{g.wreg("ax","(uint8_t)(n/d)|((uint8_t)(n%d)<<8)")}}}'
        if b in('shl','shr','sar','rol','ror','rcl','rcr'):
            const=len(op)<2 or op[1].type==X.X86_OP_IMM
            n=(op[1].imm if len(op)>1 else 1)&31 if const else None
            if const and n==0: return ';'
            nn=str(n) if const else '(ecx&31)'; bits=sz*8
            s=f'{{{pre}{t} a={x};uint32_t n={nn};'
            body=''
            if b=='shl':
                body=f'uint64_t q=(uint64_t)a<<n;{t} r=({t})q;'
                if 'C' in live: body+=f'cf=(q>>{bits})&1;'
                if 'O' in live: body+=f'of=((r>>{hi})^(uint32_t)(q>>{bits}))&1;'
            elif b=='shr':
                body=f'{t} r=({t})((uint64_t)a>>n);'
                if 'C' in live: body+='cf=((uint64_t)a>>(n-1))&1;'
                if 'O' in live: body+=f'of=a>>{hi};'
            elif b=='sar':
                body=f'{t} r=({t})((int64_t)({S[sz]})a>>n);'
                if 'C' in live: body+=f'cf=((int64_t)({S[sz]})a>>(n-1))&1;'
                if 'O' in live: body+='of=0;'
            elif b in('rol','ror'):
                k=f'uint32_t k=n&{bits-1};'
                body=k+(f'{t} r=({t})((a<<k)|((uint32_t)a>>(({bits}-k)&{bits-1})));' if b=='rol' else f'{t} r=({t})(((uint32_t)a>>k)|(a<<(({bits}-k)&{bits-1})));')
                body+='if(!k)r=a;'
                if b=='rol': body+=f'cf=r&1;of=((r>>{hi})^r)&1;'
                else: body+=f'cf=(r>>{hi})&1;of=((r>>{hi})^(r>>{hi-1}))&1;'
            else:
                body=f'{t} r=a;for(uint32_t k=n;k;k--){{'+(f'uint8_t z=r>>{hi};r=({t})((r<<1)|cf);cf=z;' if b=='rcl' else f'uint8_t z=r&1;r=({t})((r>>1)|(({t})cf<<{hi}));cf=z;')+'}'
                body+=f'of=((r>>{hi})^cf)&1;' if b=='rcl' else f'of=((r>>{hi})^(r>>{hi-1}))&1;'
            if b[0]=='s': body+=g.zsp('r',sz,live)
            body+=g.wr(i,op[0],'r',ad)
            return s+(body if const else f'if(n){{{body}}}')+'}'
        if b in('shld','shrd') and sz==4:
            n=f'{op[2].imm&31}' if op[2].type==X.X86_OP_IMM else '(ecx&31)'
            y=g.rd(i,op[1])
            e='(a<<n)|(b>>(32-n))' if b=='shld' else '(a>>n)|(b<<(32-n))'; k='(a>>(32-n))&1' if b=='shld' else '(a>>(n-1))&1'
            return f'{{{pre}uint32_t a={x},b={y},n={n};if(n){{uint32_t r={e};cf={k};of=(a^r)>>31;{g.zsp("r",4,live)}{g.wr(i,op[0],"r",ad)}}}}}'
        if b in('bt','bts','btr','btc') and sz==4:
            y=g.rd(i,op[1])
            if op[0].type==X.X86_OP_MEM and op[1].type==X.X86_OP_REG: pre=f'uint32_t p={g.ea(i,op[0])}+(uint32_t)(((int32_t)({y})>>5)*4);'
            s=f'{{{pre}uint32_t n=({y})&31,a={x};cf=(a>>n)&1;'
            if b!='bt': s+=g.wr(i,op[0],{'bts':'a|(1u<<n)','btr':'a&~(1u<<n)','btc':'a^(1u<<n)'}[b],ad)
            return s+'}'
        if b=='xlatb': return None
        return None
    def chunks(g):
        m=g.m; addrs=sorted(m.ins); f=sorted(a for a in m.funcs if a in m.ins)
        out=[]; k=0; cur=[]; fs=set(f)
        for a in addrs:
            if cur and a in fs: out.append(cur); cur=[]
            cur.append(a)
        if cur: out.append(cur)
        return out
    # Roby.exe moves the view a fixed distance on every pass of its main loop, thousands of times a second today. These changes tie it to time (see src/user.c).
    PATCH={'roby':{
        0x40a441:('before','{extern void intro_begin(void);intro_begin();}'), # intro: logo and title become one picture (user.c)
        0x40a49d:('instead','{extern int intro_picture(int);if(intro_picture(M32(ebp-0x400)))goto L40a53e;goto L40a44d;}'), # no 3 s waits or fade-outs
        0x40a510:('before','{extern void intro_end(void);intro_end();}'), # intro broken off
        0x40661d:('before','{extern void menu_begin(void);menu_begin();}'), # menu object made, before its first picture
        0x406840:('before','{extern void menu_end(void);menu_end();}'), # menu object destroyed
        0x414eb9:('before','{extern int glide_due(void);if(!glide_due())goto L415119;}'), # the view follows its target
        0x418d36:('instead','{extern uint32_t scroll_step(int);eax-=scroll_step((int)eax);}'), # pointer at the left edge; eax: position
        0x418d46:('instead','{extern uint32_t scroll_now;edx-=scroll_now;}'), 0x418d5a:('instead','{extern uint32_t scroll_now;edx-=scroll_now;}'),
        0x418d82:('instead','{extern uint32_t scroll_step(int);edx+=scroll_step((int)(M32(M32(0x473264u)+0x48u)-0x280u-edx));}'), # right edge
        0x418da0:('instead','{extern uint32_t scroll_now;eax+=scroll_now;}'), 0x418db5:('instead','{extern uint32_t scroll_now;eax+=scroll_now;}'),
    }}
    def write(g,outdir,parts):
        m=g.m; ch=g.chunks(); tag=m.name.split('.')[0].lower()
        # entry points: declared entries plus targets of jumps that cross a chunk
        ent=set(m.entries); owner={}
        for k,c in enumerate(ch):
            for a in c: owner[a]=k
        for a,i in m.ins.items():
            mn=i.mnemonic
            if (mn[0]=='j' or mn=='loop') and i.operands[0].type==X.X86_OP_IMM:
                t=i.operands[0].imm&0xffffffff
                if owner.get(t)!=owner[a]: ent.add(t)
            n=a+i.size
            if mn.split()[-1] not in STOP and mn!='call' and owner.get(n)!=owner[a]: ent.add(n)
        files=[open(f'{outdir}/{tag}_{p}.c','w') for p in range(parts)]
        for f in files: f.write('#include "../src/cpu.h"\n#include "chunk.h"\n')
        tab=open(f'{outdir}/{tag}_table.c','w'); tab.write('#include "../src/cpu.h"\n#include "table.h"\n')
        rows=[]; total=len(m.ins); done=0
        for c in ch:
            g.cur=set(c); done+=len(c); f=files[min(parts-1,done*parts//(total+1))]
            # liveness of flags
            idx={a:k for k,a in enumerate(c)}; ud=[g.fl(m.ins[a]) for a in c]; succ=[]
            for a in c:
                i=m.ins[a]; mn=i.mnemonic; s=[]; ext=False
                def tgt(t):
                    return idx.get(t,-1)
                if (mn[0]=='j' or mn=='loop') and i.operands[0].type==X.X86_OP_IMM: s.append(tgt(i.operands[0].imm&0xffffffff))
                if mn.split()[-1] not in STOP: s.append(tgt(a+i.size))
                if mn=='call': s=[-1]
                if not s: s=[-1]
                succ.append(s)
            lin=[frozenset()]*len(c); lout=[frozenset()]*len(c); ch2=True
            while ch2:
                ch2=False
                for k in range(len(c)-1,-1,-1):
                    o=frozenset().union(*[ALL if s<0 else lin[s] for s in succ[k]]); u,d=ud[k]; n=u|(o-d)
                    lout[k]=o
                    if n!=lin[k]: lin[k]=n; ch2=True
            lab=set()
            for k,a in enumerate(c):
                i=m.ins[a]; mn=i.mnemonic
                if (mn[0]=='j' or mn=='loop') and i.operands[0].type==X.X86_OP_IMM: lab.add(i.operands[0].imm&0xffffffff)
                n=a+i.size
                if mn.split()[-1] not in STOP and (k+1>=len(c) or c[k+1]!=n): lab.add(n)
                if a in m.tables: lab.update(m.tables[a][1])
            es=[a for a in c if a in ent]
            name=f'f_{c[0]:x}'
            f.write(f'uint32_t {name}(CPU*c,uint32_t pc){{ENTER;switch(pc){{')
            for a in es: f.write(f'case 0x{a:x}u:goto L{a:x};'); rows.append((a,name))
            f.write(f'default:trap(c,pc,"bad entry in {name}");}}\n')
            for k,a in enumerate(c):
                i=m.ins[a]
                if a in ent or a in lab: f.write(f'L{a:x}:;')
                s=g.emit(i,lout[k])
                how,code=g.PATCH.get(tag,{}).get(a,('',''))
                if how: s=code+(s if how=='before' else '')
                if s is None:
                    g.unk[i.mnemonic]=g.unk.get(i.mnemonic,0)+1; s=f'SAVE;trap(c,0x{a:x}u,"{i.mnemonic}");'
                f.write(f'{s} // {a:x} {i.mnemonic} {i.op_str}\n')
                n=a+i.size
                if i.mnemonic.split()[-1] not in STOP and i.mnemonic!='call' and (k+1>=len(c) or c[k+1]!=n):
                    f.write((g.goto(n) if n in m.ins else f'SAVE;trap(c,0x{n:x}u,"fell off");')+'\n')
            f.write('}\n')
        for n in sorted({n for _,n in rows}): tab.write(f'uint32_t {n}(CPU*,uint32_t);\n')
        tab.write(f'const Entry {tag}_entries[]={{\n'+''.join(f'{{0x{a:x}u,{n}}},\n' for a,n in rows)+'{0,0}};\n')
        for f in files+[tab]: f.close()
        print(m.name,'chunks',len(ch),'insns',total,'entries',len(rows),'trapped',g.unk)
def image(m,out):
    """Writes the module as it lies in memory (headers, data, resources, relocated) for embedding into the program."""
    n=m.pe.OPTIONAL_HEADER.SizeOfHeaders; d=bytearray(m.img); d[:n]=m.pe.__data__[:n]; d=bytes(d).rstrip(b'\0'); tag=m.name.split('.')[0].lower()
    open(f'{out}/{tag}_data.bin','wb').write(d)
    open(f'{out}/{tag}_data.c','w').write(f'#include "../src/cpu.h"\nconst uint8_t {tag}_image[]={{\n#embed "{tag}_data.bin"\n}};\nconst uint32_t {tag}_image_size=sizeof {tag}_image;\n')
if __name__=='__main__':
    src,out=sys.argv[1:3]; os.makedirs(out,exist_ok=True)
    open(out+'/chunk.h','w').write('''#pragma once
#define LOAD eax=c->r[0];ecx=c->r[1];edx=c->r[2];ebx=c->r[3];esp=c->r[4];ebp=c->r[5];esi=c->r[6];edi=c->r[7]
#define SAVE c->r[0]=eax;c->r[1]=ecx;c->r[2]=edx;c->r[3]=ebx;c->r[4]=esp;c->r[5]=ebp;c->r[6]=esi;c->r[7]=edi
#define LOADF cf=c->cf;zf=c->zf;sf=c->sf;of=c->of;pf=c->pf
#define SAVEF c->cf=cf;c->zf=zf;c->sf=sf;c->of=of;c->pf=pf
#define ENTER uint32_t eax,ecx,edx,ebx,esp,ebp,esi,edi;uint8_t cf,zf,sf,of,pf;LOAD;LOADF
#define RET(x) do{uint32_t pc_=(x);SAVE;SAVEF;return pc_;}while(0)
''')
    open(out+'/table.h','w').write('#pragma once\ntypedef struct{uint32_t a;Chunk f;}Entry;\n')
    for (n,b),parts in zip(MODS,(8,10,4,1)): m=discover(load(src+'/'+n,n,b)); Gen(m).write(out,parts); image(m,out)
