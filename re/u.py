# SPDX-License-Identifier: GPL-3.0-or-later
# Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
# This program is free software under the GNU GPL v3 or later; see LICENSE.
import capstone,struct,re,pefile
pe=pefile.PE('/home/df/Air Strike 3D/AirStrike3D.exe')
IB=pe.OPTIONAL_HEADER.ImageBase
img=bytearray(pe.get_memory_mapped_image())
iat={}
for e in pe.DIRECTORY_ENTRY_IMPORT:
    for i in e.imports: iat[i.address]=e.dll.decode()+'!'+(i.name.decode() if i.name else '#%d'%i.ordinal)
md=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_32)
TEXT_END=0x401000+0x2f120
def rd(va,n): return bytes(img[va-IB:va-IB+n])
def u32(va): return struct.unpack_from('<I',img,va-IB)[0]
def cs(va):
    e=img.index(b'\0',va-IB); return img[va-IB:e].decode('latin1')
def xref(va):
    b=struct.pack('<I',va); r=[]; i=img.find(b)
    while i>=0:
        if IB+i<TEXT_END: r.append(IB+i)
        i=img.find(b,i+1)
    return r
def calls_to(t):
    r=[]
    for off in range(0x1000,TEXT_END-IB-5):
        if img[off]==0xe8 and (struct.unpack_from('<i',img,off+1)[0]+IB+off+5)&0xffffffff==t: r.append(IB+off)
    return r
def ann(i):
    s=i.op_str
    for m in re.findall(r'0x[0-9a-f]{6,7}',s):
        a=int(m,16)
        if a in iat: s+='   ; '+iat[a]
        elif TEXT_END<=a<IB+len(img)-4:
            try:
                if 'qword' in s: s+='   ; d=%g'%struct.unpack_from('<d',img,a-IB)[0]; continue
                c=cs(a)
                if len(c)>2 and c.isprintable(): s+='   ; "'+c[:60]+'"'
                else: s+='   ; f=%g'%struct.unpack_from('<f',img,a-IB)[0]
            except: pass
    return s
def dis(va,n=300):
    for i in md.disasm(rd(va,n),va):
        print(hex(i.address),i.mnemonic,ann(i))
def func_start(va):
    a=va
    while a>0x401000:
        if rd(a-1,1) in(b'\xcc',b'\xc3',b'\x90') and rd(a,1) in (b'\x55',b'\x83',b'\x81',b'\x56',b'\x53',b'\x6a',b'\x8b',b'\x64',b'\x51',b'\x57',b'\xa1',b'\xd9',b'\xb8'): return a
        a-=1
