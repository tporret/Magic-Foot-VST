"""Offline AH Chorus1 reamp comparison. Run from the MagicFoot project root."""
from pathlib import Path
import subprocess
import numpy as np

SR = 44100
def read(suffix):
    data = subprocess.check_output(["ffmpeg", "-v", "error", "-i", f"VST-MagicFoot-{suffix}.wav",
                                    "-ar", str(SR), "-ac", "2", "-f", "f32le", "-"])
    return np.frombuffer(data, dtype="<f4").reshape(-1, 2).astype(float)

def db(power):
    return 10*np.log10(np.maximum(power,1.e-24))

def compare():
    di, old, yam = map(read, ("di", "vst-fx", "yamaha-magicstomp"))
    now = np.fromfile(Path("build-release/mf7-ah.f32"), dtype="<f4").reshape(-1,2).astype(float)
    assert now.shape == di.shape
    audio = {"DI":di, "Recorded VST":old, "Current":now, "UB99 MkII":yam}
    # Common active passage, before the final decay.
    section = slice(5*SR,47*SR)
    print("5-47 s            RMS dBFS   peak dBFS    L/R corr   side/mid dB")
    spectra = {}
    n = 8192
    f = np.fft.rfftfreq(n,1/SR)
    for name,x in audio.items():
        z = x[section]
        l,r = z.T
        print(f"{name:15s} {db(np.mean(z*z)):9.3f} {db(np.max(z*z)):11.3f} {np.corrcoef(l,r)[0,1]:11.4f} {db(np.mean((l-r)**2)/np.mean((l+r)**2)):11.3f}")
        frames = np.lib.stride_tricks.sliding_window_view(z,n,axis=0)[::n//2]
        spectra[name] = np.mean(abs(np.fft.rfft(frames*np.hanning(n)))**2,axis=(0,1))
    print("Current vs recorded VST correlation", np.corrcoef(now.ravel(),old.ravel())[0,1],
          "residual dBFS",db(np.mean((now-old)**2)))
    delta = db(np.mean(yam[section]**2)/np.mean(now[section]**2))
    print("UB99 minus current, dB",delta)
    print("Band Hz   UB99 minus current after RMS matching / current band share dB")
    edges = (40,100,200,400,800,1600,3200,6400,10000,16000)
    for lo,hi in zip(edges,edges[1:]):
        ix = (f>=lo)&(f<hi)
        a,b = (spectra[k][ix].sum() for k in ("UB99 MkII","Current"))
        print(f"{lo:5d}-{hi:5d} {db(a/b)-delta:+6.2f} {db(b/spectra['Current'].sum()):7.2f}")
    for start in (5,15,25,35):
        sl = slice(start*SR,(start+10)*SR)
        print(f"{start}-{start+10}s gain delta {db(np.mean(yam[sl]**2)/np.mean(now[sl]**2)):.2f} dB")
    return di[:,0],now,yam


def tap_motion(di, y, start, end):
    # Estimate delay changes using phase-weighted short-time correlations.
    # Use the section with stable direct lag. Exclude the dry peak.
    n, hop = 8192,1024
    f = np.fft.rfftfreq(n,1/SR)
    def stft(z):
        frames = np.lib.stride_tricks.sliding_window_view(z[start*SR:end*SR],n)[::hop]
        return np.fft.rfft(frames*np.hanning(n))
    X = stft(di)
    direct = stft(y.mean(axis=1))*X.conj()
    ir0 = np.fft.irfft((direct/(abs(direct)+.00001)).mean(axis=0)*(f<8000)*(f>300))
    offset = int(np.argmax(abs(ir0[:480])))
    print(f"{start}-{end}s direct peak proxy {offset} samples")
    for c,centres in enumerate(((23.5,47.5),(29.9,38))):
        h = stft(y[:,c])*X.conj()
        ir = np.fft.irfft((h/(abs(h)+.0001))*(f<6500)*(f>800))
        for centre in centres:
            k = round(centre*SR/1000)+offset
            band = abs(ir[:,k-110:k+111])
            lag = (band.argmax(1)+k-110-offset)*1000/SR
            quality = band.max(1) / np.sqrt(np.mean(band**2,axis=1))
            use = quality > 3.7
            t = np.arange(len(band))[use]*hop/SR
            lag = lag[use]
            if len(t)<50 or np.var(lag)<1.e-10:
                print(f"{centre} ms: insufficient motion data")
                continue
            grid = np.arange(.1,2,.001)
            def fit(rate):
                m = np.column_stack([np.ones(len(t)),np.cos(t*2*np.pi*rate),np.sin(t*2*np.pi*rate)])
                coeff = np.linalg.lstsq(m,lag,rcond=None)[0]
                r = 1 - np.var(lag-m@coeff)/np.var(lag)
                return r,rate,coeff[0],np.linalg.norm(coeff[1:])
            score, speed, delay, depth = max(map(fit,grid))
            print(f"{'LR'[c]} {centre:.1f}  centre {delay:.3f} ms, speed {speed:.3f} Hz, depth {depth:.3f} ms, R2 {score:.2f}, windows {len(t)}")

if __name__ == "__main__":
    di,now,yam = compare()
    for name,y in (("Current",now),("UB99 MkII",yam)):
        print(name)
        for start,end in ((5,25),(26,47)):
            tap_motion(di,y,start,end)
