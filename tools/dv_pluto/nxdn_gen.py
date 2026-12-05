#!/usr/bin/env python3
"""Host-only experimental clear EHR waveform generator for the existing Pluto kit.
Uses externally encoded, owner-created speech (DMR-order AMBE72 hex words).
No hardware or transmission actions. Outputs private test artifacts.
TS 1-A v2.0 sections 3.3/3.4, 4.4-4.6, 5.2, 6.3; FACCH encoding follows
our first-party host test. This is a narrow lab pattern, not a full radio stack.
"""
import argparse
import hashlib
import json
from pathlib import Path
import numpy as np

FS = 48000
def bits(value, n):
    return [(value >> (n-1-i)) & 1 for i in range(n)]
def crc(data, width, poly):
    r = (1 << width)-1
    for b in data:
        feedback = (r >> (width-1)) ^ b
        r = ((r << 1) & ((1 << width)-1)) ^ (poly if feedback else 0)
    return bits(r,width)
def conv(data):
    r=0
    out=[]
    for b in data:
        r=((r<<1)|b)&31
        out.extend(((r&0x19).bit_count()&1,(r&0x17).bit_count()&1))
    return out
def interleave(data,rows,cols):
    assert len(data)==rows*cols
    return [data[(i%cols)*rows+i//cols] for i in range(len(data))]
def sacch(structure,ran,fragment):
    d=bits(structure,2)+bits(ran,6)+fragment
    assert len(d)==26
    return interleave([b for i,b in enumerate(conv(d+crc(d,6,0x27)+[0]*4)) if i%6!=5],12,5)
def facch(msg):
    d=[b for x in msg for b in bits(x,8)]
    assert len(d)==80
    return interleave([b for i,b in enumerate(conv(d+crc(d,12,0x80f)+[0]*4)) if i%4!=1],16,9)
def dibits(d):
    return [(d[i]<<1)|d[i+1] for i in range(0,len(d),2)]
def frame(body,fragment,structure,steal,ran=1,function=2):
    # RDCH, outbound; parity protects RFCT and FCT only.
    lich=(2<<6)|(function<<4)|(steal<<2)|2
    lich|=(lich>>4).bit_count()&1
    raw=[(b<<1)|1 for b in bits(lich,8)]+dibits(sacch(structure,ran,fragment))+dibits(body)
    assert len(raw)==182
    pn=0xe4
    for i in range(len(raw)):
        raw[i]^=(pn&1)<<1
        pn=(pn>>1)|(((pn^(pn>>4))&1)<<8)
    return dibits(bits(0xcdf59,20))+raw
def build(rate,words,src=1,dst=2,ran=1):
    if rate not in (48,96) or not words or len(words)%16:
        raise ValueError("rate 48/96 and positive multiple of 16 words required")
    if any(len(w)!=9 for w in words):
        raise ValueError("AMBE72 words must be nine bytes")
    if not (0<src<65536 and 0<dst<65536 and 0<=ran<64):
        raise ValueError("source and destination are 1..65535, RAN is 0..63")
    # fictional lab identities; no cipher/key, group half-duplex EHR
    unit=[src>>8,src&255,dst>>8,dst&255]
    msg=bytes([1,0,0x20|(2 if rate==96 else 0),*unit,0,0,0])
    message=[b for x in msg[:9] for b in bits(x,8)]
    control=facch(msg)*2
    # TS 1-A 4.4.3: extended RDCH preamble followed by 24-bit sync prefix.
    baud=2400 if rate==48 else 4800
    stream=[1,1,3,3]*(baud*16//400)+dibits(bits(0x5775fd,24))
    # Repeat the clear non-superframe header during receiver acquisition.
    # This bounded lab lead-in carries no speech.
    for _ in range(3 if rate==48 else 4):
        stream+=frame(control,[0]*18,0,0,function=0,ran=ran)
    if rate==48:
        for i in range(0,len(words),4):
            part=(i//4)%4
            payload=[b for w in words[i:i+4] for x in w for b in bits(x,8)]
            stream+=frame(payload,message[18*part:18*(part+1)],3-part,3,ran=ran)
    else:
        # narrow bracketing pattern already observed by our historical gate.
        for i in range(0,len(words),4):
            part=(i//4*2)%4
            stream+=frame(control,message[18*part:18*(part+1)],3-part,0,ran=ran)
            part=(part+1)%4
            payload=[b for w in words[i:i+4] for x in w for b in bits(x,8)]
            stream+=frame(payload,message[18*part:18*(part+1)],3-part,3,ran=ran)
        stream+=frame(control,message[:18],3,0,ran=ran)
    # Known TX release message; never passes the clear-VCALL gate.
    release=bytes([8,0,0x20,*unit,0,0,0])
    stream+=frame(facch(release)*2,[0]*18,0,0,function=0,ran=ran)
    return stream
def modulate(rate,stream):
    baud=2400 if rate==48 else 4800
    sps=FS//baud
    outer=1050 if rate==48 else 2400
    # TS 1-A 3.4: H(f)*P(f), RRC alpha .2 times sinc.
    n=4800
    f=np.fft.rfftfreq(n,1/FS)
    lo,hi=.4*baud,.6*baud
    h=np.zeros_like(f)
    h[f<=lo]=1
    band=(f>lo)&(f<hi)
    h[band]=np.cos(np.pi*(f[band]-lo)/(.4*baud))
    h*=np.sinc(f/baud)
    span=8*sps
    taps=np.roll(np.fft.irfft(h,n),span)[:2*span+1]
    taps*=sps/taps.sum()
    impulse=np.zeros(len(stream)*sps)
    impulse[::sps]=np.array([1/3,1,-1/3,-1])[stream]*outer
    freq=np.convolve(impulse,taps,mode="same")
    freq=np.concatenate((np.zeros(FS//20),freq,np.zeros(FS//10)))
    return np.exp(2j*np.pi*np.cumsum(freq)/FS).astype(np.complex64)
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("rate",type=int,choices=[48,96])
    p.add_argument("input",type=Path)
    p.add_argument("out",type=Path)
    p.add_argument("--words",type=int,default=304)
    p.add_argument("--src",type=int,default=1)
    p.add_argument("--dst",type=int,default=2)
    p.add_argument("--ran",type=int,default=1)
    a=p.parse_args()
    if a.words<=0 or a.words%16 or a.words>304:
        p.error("words must be a multiple of 16, at most 304 for the bounded bench cycle")
    raw=a.input.read_text().split()
    if len(raw)<a.words or any(len(w)!=18 for w in raw[:a.words]):
        p.error("insufficient or malformed AMBE72 input")
    words=[bytes.fromhex(w) for w in raw[:a.words]]
    stream=build(a.rate,words,a.src,a.dst,a.ran)
    bb=modulate(a.rate,stream)
    label=dict(mode="nxdn"+str(a.rate),frames_sent=[w.hex() for w in words],src=a.src,dst=a.dst,ran=a.ran,cc=None,slot=None,symbols=len(stream),seconds=len(bb)/FS,baseband_rate=FS,
               baseband_sha256=hashlib.sha256(bb.tobytes()).hexdigest(),source_sha256=hashlib.sha256(b"".join(words)).hexdigest(),experimental=True)
    np.savez(a.out,baseband=bb,label=json.dumps(label))
    iq=np.column_stack((bb.real,bb.imag))
    np.rint(iq*32760).astype("<i2").tofile(a.out.with_suffix(".cs16"))
    print(json.dumps({**label,"frames_sent":len(words)}))
if __name__=="__main__":
    main()
