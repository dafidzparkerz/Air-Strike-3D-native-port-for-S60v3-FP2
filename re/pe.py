# SPDX-License-Identifier: GPL-3.0-or-later
# Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
# This program is free software under the GNU GPL v3 or later; see LICENSE.
import pefile,capstone,sys,re
pe=pefile.PE('/home/df/Air Strike 3D/AirStrike3D.exe')
IB=pe.OPTIONAL_HEADER.ImageBase
def secs():
    for s in pe.sections: yield s.Name.rstrip(b'\0').decode(),IB+s.VirtualAddress,s.get_data()
img={}
def read(va,n):
    for nm,b,d in secs():
        if b<=va<b+len(d): return d[va-b:va-b+n]
def dis(va,n=400):
    md=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_32)
    for i in md.disasm(read(va,n),va): print(hex(i.address),i.mnemonic,i.op_str)
