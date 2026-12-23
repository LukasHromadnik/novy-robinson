"""Finds all reachable x86 code in the game's PE files, using relocation data."""
import pefile, struct, capstone, bisect
from capstone import x86 as X
MODS=[('Roby.exe',0x400000),('Ngi32.dll',0x10000000),('MiniGame.dll',0x11000000),('NAV32.DLL',0x12000000)]
class Mod: pass
def load(path,name,base):
    m=Mod(); m.name=name; m.base=base; p=pefile.PE(path); m.pe=p
    ob=p.OPTIONAL_HEADER.ImageBase; m.size=p.OPTIONAL_HEADER.SizeOfImage
    img=bytearray(m.size); raw=open(path,'rb').read()
    for s in p.sections:
        n=min(s.SizeOfRawData, m.size-s.VirtualAddress); img[s.VirtualAddress:s.VirtualAddress+n]=raw[s.PointerToRawData:s.PointerToRawData+n].ljust(n,b'\0')
    m.rel=set(); d=(base-ob)&0xffffffff
    for b in p.DIRECTORY_ENTRY_BASERELOC:
        for e in b.entries:
            if e.type==3:
                v,=struct.unpack_from('<I',img,e.rva); struct.pack_into('<I',img,e.rva,(v+d)&0xffffffff); m.rel.add(base+e.rva)
    m.img=img; t=p.sections[0]; m.t0=base+t.VirtualAddress; m.t1=m.t0+t.Misc_VirtualSize
    m.entry=base+p.OPTIONAL_HEADER.AddressOfEntryPoint
    m.exports={s.ordinal:(base+s.address,(s.name or b'').decode()) for s in getattr(p,'DIRECTORY_ENTRY_EXPORT',Mod()).symbols} if hasattr(p,'DIRECTORY_ENTRY_EXPORT') else {}
    return m
def u32(m,a): return struct.unpack_from('<I',m.img,a-m.base)[0]
STOP={'ret','retf','jmp','hlt','int3','iretd','ljmp','ud2'}
def discover(m):
    md=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_32); md.detail=True
    ins={}; funcs=set(); entries=set(); leaders=set(); bad=set(); covered=set(); tables={}
    intext=lambda a:m.t0<=a<m.t1
    work=[]
    def add(a,kind):
        if not intext(a): return
        leaders.add(a)
        if kind!='j': entries.add(a)
        if kind=='f': funcs.add(a)
        if a not in ins and a not in bad: work.append(a)
    add(m.entry,'f')
    for a,_ in m.exports.values(): add(a,'f')
    for r in m.rel:
        if not intext(r) and intext(u32(m,r)): add(u32(m,r),'f')
    def run():
        while work:
            a=work.pop()
            while a not in ins and intext(a):
                g=list(md.disasm(bytes(m.img[a-m.base:a-m.base+16]),a,1))
                if not g: bad.add(a); break
                i=g[0]; ins[a]=i; covered.update(range(a,a+i.size)); mn=i.mnemonic
                nxt=a+i.size
                op=i.operands[0] if i.operands else None
                if mn=='call':
                    if op.type==X.X86_OP_IMM: add(op.imm&0xffffffff,'f')
                    entries.add(nxt); leaders.add(nxt)
                elif mn[0]=='j' or mn.startswith('loop'):
                    if op.type==X.X86_OP_IMM:
                        add(op.imm&0xffffffff,'j')
                        if mn!='jmp': leaders.add(nxt)
                    elif op.type==X.X86_OP_MEM and intext(op.mem.disp&0xffffffff) :
                        t=op.mem.disp&0xffffffff; k=t; l=[]
                        while k in m.rel and intext(u32(m,k)) and k not in covered: l.append(u32(m,k)); add(u32(m,k),'t'); k+=4
                        tables[a]=(t,l)
                # code pointers used as immediates
                for o in i.operands:
                    if o.type==X.X86_OP_IMM and mn not in('call',) and not(mn[0]=='j') and intext(o.imm&0xffffffff) and any((a+q) in m.rel for q in range(i.size)): add(o.imm&0xffffffff,'f')
                if mn.split()[-1] in STOP: break
                a=nxt
    run()
    # leftover relocations in .text are jump-table slots (or dead code)
    left=[r for r in sorted(m.rel) if intext(r) and r not in covered and intext(u32(m,r))]
    m.left=left
    # only accept leftovers adjacent to a known table
    known=set()
    for t,l in tables.values(): known.update(range(t,t+4*len(l),4))
    ch=True
    while ch:
        ch=False
        for r in left:
            if r not in known and r not in covered and (r+4 in known or r-4 in known): known.add(r); add(u32(m,r),'t'); ch=True
        run()
    while True:   # remaining slots belong to dead or oddly indexed tables; translate their targets as well
        o=[r for r in left if r not in known and r not in covered]
        if not o: break
        for r in o: known.add(r); add(u32(m,r),'t')
        run()
    m.ins,m.funcs,m.entries,m.leaders,m.bad,m.tables,m.covered=ins,funcs,entries,leaders,bad,tables,covered
    m.orphans=[r for r in left if r not in known and r not in covered]
    return m
if __name__=='__main__':
    import sys,collections
    for n,b in MODS:
        m=discover(load(sys.argv[1]+'/'+n,n,b)); print('==',n,'insns',len(m.ins),'funcs',len(m.funcs),'entries',len(m.entries),'bad',[hex(x) for x in m.bad][:10],'orphans',len(m.orphans),[hex(x) for x in m.orphans[:12]])
        ov=[a for a in m.ins if any((a+k) in m.ins for k in range(1,m.ins[a].size))]; print(' overlapping',[(hex(a),m.ins[a].mnemonic+' '+m.ins[a].op_str) for a in ov[:12]],len(ov))
        w=[]; c=collections.Counter(); ij=[]; prv=[]
        for a,i in m.ins.items():
            c[i.mnemonic]+=1
            for o in i.operands[:1]:
                if o.type==X.X86_OP_MEM and m.t0<=(o.mem.disp&0xffffffff)<m.t1 and i.mnemonic not in('cmp','test','push','call','jmp'): w.append(f'{a:x} {i.mnemonic} {i.op_str}')
            if i.mnemonic=='jmp' and i.operands[0].type!=X.X86_OP_IMM and a not in m.tables: ij.append(f'{a:x} {i.op_str}')
            if i.mnemonic in('in','out','hlt','int3','int','cli','sti','rdtsc','cpuid','insb','outsb','insd','outsd','bound','les','aaa','retf','ljmp','arpl'): prv.append(f'{a:x} {i.mnemonic}')
        print(' text writes',w[:20],len(w)); print(' indirect jmps',len(ij),ij[:40]); print(' odd',prv[:60]); print(' tables',len(m.tables),'empty',[hex(a) for a,(t,l) in m.tables.items() if not l]); print(' ',dict(c.most_common()))
