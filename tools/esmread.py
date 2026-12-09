import struct, zlib, mmap
class Rec:
    __slots__=("tag","flags","fid","off","size","data_off","f")
def subs(data):
    i=0; big=None; out=[]
    while i+6<=len(data):
        t=data[i:i+4].decode('latin1'); n=struct.unpack_from('<H',data,i+4)[0]; i+=6
        if t=='XXXX': big=struct.unpack_from('<I',data,i)[0]; i+=n; continue
        if big is not None: n=big; big=None
        out.append((t,data[i:i+n])); i+=n
    return out
class ESM:
    def __init__(s,path):
        s.f=open(path,'rb'); s.m=mmap.mmap(s.f.fileno(),0,access=mmap.ACCESS_READ)
    def payload(s,off):
        tag,size,flags,fid=struct.unpack_from('<4sIII',s.m,off)
        d=s.m[off+24:off+24+size]
        if flags&0x40000: d=zlib.decompress(d[4:])
        return d
    def walk(s,start=0,end=None,path=()):
        # yields (kind, tag/label, off, size, flags, fid, path)
        i=start; end=end or len(s.m)
        while i<end:
            tag=s.m[i:i+4]
            if tag==b'GRUP':
                size,label,gtype=struct.unpack_from('<I4si',s.m,i+4)
                yield ('G',label,i,size,gtype,None,path)
                yield from s.walk(i+24,i+size,path+((label,gtype),))
                i+=size
            else:
                size,flags,fid=struct.unpack_from('<III',s.m,i+4)
                yield ('R',tag.decode(),i,size,flags,fid,path)
                i+=24+size
