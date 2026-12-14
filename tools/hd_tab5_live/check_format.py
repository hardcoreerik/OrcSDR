"""Generate synthetic format fixtures in memory and run the C++ preflight."""
import io
import subprocess
import sys
import struct
import zlib
from PIL import Image

def encode(fmt, size=(240,180), **kwargs):
    out=io.BytesIO()
    Image.new("RGB",size,(40,80,120)).save(out,fmt,**kwargs)
    return out.getvalue()

cases=[]
for fmt,mime in (("PNG",0x4f328ca0),("JPEG",0x1e653e9c)):
    good=encode(fmt)
    cases.extend([(mime,good,True),(0,good,False),(mime,encode(fmt,(513,128)),False),
                  (mime,good+b"trailing",False),(mime,good[:7],False)])
    for i in range(len(good)):
        cases.append((mime,good[:i],False))
    if fmt=="JPEG":
        cases.append((mime,encode(fmt,progressive=True),False))
    else:
        bad=bytearray(good)
        bad[42]^=1
        cases.append((mime,bad,False))
        bad=bytearray(good)
        bad[16:20]=bytes(4)
        bad[29:33]=struct.pack(">I",zlib.crc32(bad[12:29]))
        cases.append((mime,bad,False))
wire=b"".join(struct.pack("<III",m,len(b),ok)+b for m,b,ok in cases)
subprocess.run([sys.argv[1]],input=wire,check=True)
print("PASS",len(cases),"format cases")
