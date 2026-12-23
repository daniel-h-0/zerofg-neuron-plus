"""Check A/B differ at only the low byte of the private read-only switch."""
from pathlib import Path
import struct
import sys


def offset(data):
    if data[:6]!=b"\x7fELF\x01\x01":
        raise ValueError("expected ELF32 little endian")
    header=struct.unpack_from("<16s2H5I6H",data)
    if header[1:3]!=(3,164):
        raise ValueError("expected ET_DYN Hexagon")
    sections=[struct.unpack_from("<10I",data,header[6]+i*header[11]) for i in range(header[12])]
    found=[]
    for h in sections:
        if h[1]!=2:
            continue
        strings=sections[h[6]][4]
        for i in range(h[4],h[4]+h[5],h[9]):
            name,addr,size,info,visibility,index=struct.unpack_from("<3I2BH",data,i)
            if not data.startswith(b"_ZN7protect7enabledE\0",strings+name):
                continue
            sec=sections[index]
            if ((info>>4 and visibility&3!=2) or info&15!=1 or size!=4 or sec[2]&7!=2
                    or sec[1]!=1 or not (sec[3]<=addr<=sec[3]+sec[5]-4)):
                raise ValueError("switch must be a private 4-byte read-only object")
            found.append(sec[4]+addr-sec[3])
    [result]=found
    return result


def check(root):
    a,b=((root/arm/"neuron_fg/1080/libresident_skel.so").read_bytes() for arm in ("A","B"))
    index=offset(a)
    if offset(b)!=index or a[index:index+4]!=bytes(4) or b!=a[:index]+b"\1"+a[index+1:]:
        raise ValueError("unexpected A/B binary difference")
    print("Exactly one byte differs at",hex(index),"in protect::enabled")


def emit(root):
    # The SDK linker varies relocation ordering even between two links
    # against the same renderer object. Stamp our own hidden constant once.
    a=(root/"A/neuron_fg/1080/libresident_skel.so").read_bytes()
    i=offset(a)
    if a[i:i+4]!=bytes(4):
        raise ValueError("expected the control build")
    with (root/"B/neuron_fg/1080/libresident_skel.so").open("xb") as f:
        f.write(a[:i]+b"\1"+a[i+1:])


if __name__=="__main__":
    if sys.argv[2:]==["--emit"]:
        emit(Path(sys.argv[1]))
    check(Path(sys.argv[1]))
