"""Make a repeatable, low-level reamp probe. No music or player input required."""
import wave
import numpy as np

sr = 44100
x = np.zeros(38*sr)
x[2*sr] = 10**(-21/20)
# Independent random samples avoid ambiguity between delayed repeats.
n = 24*sr
noise = np.random.default_rng(704).standard_normal(n)
freq = np.fft.rfftfreq(n, 1/sr)
noise = np.fft.irfft(np.fft.rfft(noise)*((freq>=80)&(freq<=10000)))
fade = np.sin(np.linspace(0,np.pi/2,sr//10))**2
noise[:len(fade)] *= fade
noise[-len(fade):] *= fade[::-1]
x[8*sr:32*sr] = noise*.01/np.std(noise)
assert np.max(abs(x)) < .09
pcm = np.rint(x*8388607).astype("<i4").view("u1").reshape(-1,4)[:,:3]
with wave.open("MF7-UB99-probe.wav","wb") as f:
    f.setparams((2,3,sr,0,"NONE",""))
    f.writeframes(np.tile(pcm,(1,2)).tobytes())
