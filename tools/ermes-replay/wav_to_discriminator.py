# Turns a 2-channel 16-bit IQ WAV into the 38.4 kS/s discriminator stream the ERMES decoder reads.
# Usage: python wav_to_discriminator.py <centre offset Hz> <out.f32> <in.wav>   (centre offset only needs to be rough)
import sys,wave,numpy as np
off=float(sys.argv[1]); out=sys.argv[2]
w=wave.open(sys.argv[3])
FS=w.getframerate()
if w.getnchannels()!=2 or w.getsampwidth()!=2:
    sys.exit("need a 2-channel 16-bit IQ WAV")
d=np.frombuffer(w.readframes(w.getnframes()),'<i2').astype(np.float32).reshape(-1,2)
x=(d[:,0]+1j*d[:,1]).astype(np.complex64)
n=np.arange(len(x));x=x*np.exp(-2j*np.pi*off*n/FS).astype(np.complex64)
X=np.fft.fft(x);f=np.fft.fftfreq(len(x),1/FS);X[np.abs(f)>9000]=0;x=np.fft.ifft(X)
fr=np.angle(x[1:]*np.conj(x[:-1]))*FS/(2*np.pi)/19200.0
t=np.arange(0,len(fr)-1,FS/38400)
y=np.interp(t,np.arange(len(fr)),fr).astype(np.float32)
y.tofile(out);print(len(y),'samples, mean',y.mean(),'std',y.std())
