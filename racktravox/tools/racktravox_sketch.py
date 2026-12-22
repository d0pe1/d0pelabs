"""d0pe.labs Racktravox design study. Run with Python 3, NumPy and SciPy.
Writes a 145 BPM, seven-section comparison in the working directory.
Original test signals. No hardware samples. A static-coefficient offline model,
not the Rack implementation. All matrix indices in this script are zero-based.
"""
from pathlib import Path
import numpy as np
from scipy import signal
from scipy.io.wavfile import write

FS, BPM = 48000, 145
F = np.array([230,320,560,830,1200,1700,2300,3200,4500,5400.])
STEP = FS * 60 / BPM / 4
N = round(32 * STEP)
t = np.arange(N) / FS
rng = np.random.default_rng(8149)

def band(x, f, q, kind):
    # Bilinear SVF at a constant frequency. BP has unity centre gain.
    g = np.tan(np.pi*f/FS)
    a = [1+g/q+g*g, 2*(g*g-1), 1-g/q+g*g]
    b = {'LP': [g*g,2*g*g,g*g], 'BP':[g/q,0,-g/q], 'HP':[1,-2,1]}[kind]
    return signal.lfilter(b, a, x)

def follow(x, attack=.002, release=.045):
    up,down = [float(-np.expm1(-1/(FS*k))) for k in (attack,release)]
    y = 0.
    out = np.empty_like(x)
    for i, v in enumerate(np.abs(x)):
        y += (v-y)*(up if v>y else down)
        out[i] = y
    return out

def make_program():
    out = np.zeros(N)
    for i in range(32):
        p = round(STEP*i)
        u = t[:min(N-p, int(.41*FS))]
        w = rng.standard_normal(len(u))
        hit = np.zeros_like(u)
        if i in (0,4,8,11,14,16,20,23,26,28):
            phase = 49*u+3.45*(1-np.exp(-u/.017))
            hit += .82*np.tanh(1.7*np.sin(2*np.pi*phase))*np.exp(-u/.096)
            hit += .14*w*np.exp(-u/.002)
        if i%16 in (4,12) or i==30:
            for d in (0,.009,.017):
                hit += .50*band(w,1720,1.3,'BP')*np.exp(-np.maximum(u-d,0)/.042)*(u>=d)
            hit += .34*np.sin(2*np.pi*207*u)*np.exp(-u/.055)
        if i%4 in (2,3) or i in (5,13,17,25):
            hit += (.26 if i%4==2 else .12)*band(w,7000,.8,'HP')*np.exp(-u/(.048 if i%4==2 else .012))
        if i in (1,7,9,13,17,21,24,29,31):
            f = [349,523,659,932,395][i%5]
            hit += .31*np.sin(2*np.pi*f*u+2.7*np.sin(2*np.pi*f*1.41*u))*np.exp(-u/.058)
        out[p:p+len(u)] += hit
    return np.tanh(1.5*out)

def make_carrier():
    # Detuned saw chord, harmonic partials truncated below Nyquist.
    base = np.array([55,110,130.8128,164.8138,246.9417])
    out = np.zeros(N)
    for i,f in enumerate(base):
        for cents in (-4.,4.):
            freq = f * 2**(cents/1200)
            k = np.arange(1, int(20000/freq)+1)
            table = np.fft.irfft(np.r_[0, 1j/k], n=8192)*4096
            phase = ((freq*t+rng.random())%1)*8192
            out += [1,.75,.68,.58,.47][i]*np.interp(phase,np.arange(8193),np.r_[table,table[0]])
    return np.tanh(.28*out)

def analyze(program):
    return np.stack([np.clip(4*follow(band(program,f,.7071 if i in (0,9) else 2.5,
            'LP' if i==0 else 'HP' if i==9 else 'BP')),0,1) for i,f in enumerate(F)])

def synth(carrier, shift=0.):
    return np.stack([band(carrier,f*2**shift, .85 if i==0 else 4.,'LP' if i==0 else 'BP')
                     for i,f in enumerate(F)])

def stereo(x):
    return np.column_stack((x,x))

def audition():
    p,c = make_program(),make_carrier()
    e, b = analyze(p),synth(c)
    assert np.allclose(analyze(p), e, rtol=0, atol=0)
    # Isolate single variables in the middle three passes.
    direct = np.sum(e*b,axis=0)
    shifted = np.sum(e*synth(c,.75),axis=0)
    rotated = np.sum(np.roll(e,3,axis=0)*b,axis=0)
    # Freeze three drum shapes. Each shape holds for a beat, including its morph.
    frames = e[:,[round(STEP*k+.021*FS) for k in (0,1,2)]]
    seq = [0,1,2,1,0,2,1,2]
    h = np.arange(N)/(4*STEP)
    j = np.minimum(h.astype(int),7)
    a = np.clip((h-j-.55)/.45,0,1)
    a = a*a*(3-2*a)
    y = frames[:,np.take(seq,j)]*(1-a)+frames[:,np.take(seq,(j+1)%8)]*a
    frozen = np.sum(y*b,axis=0)
    # Keep the bass on-grid. Delay only control signals, swap upper excitation.
    b2 = b.copy()
    noise = rng.uniform(-1,1,N)
    for i in (7,8,9):
        b2[i] = .42*band(noise,F[i],2.2,'BP')
    canon = np.zeros((N,2))
    for i,(delay,pan) in enumerate(zip([0,0,1,2,3,1,2,3,1,2],[0,0,-.6,.6,-.7,.7,-.5,.5,-.4,.4])):
        d = round(STEP*delay)
        env = np.pad(e[i],(d,0))[:N]
        canon += (env*b2[i])[:,None] * np.sqrt([1-pan,1+pan])
    names = ['Program','Carrier','Direct','Shift +9 st','Rotate +3','Held frames','Control canon']
    clips = [stereo(x) for x in (p,c,direct,shifted,rotated,frozen)]+[canon]
    for i,(name,x) in enumerate(zip(names,clips)):
        # Audition trim per section, never per band. Preserve transients.
        x *= min(.125/np.sqrt(np.mean(x*x)), .88/np.max(np.abs(x)))
        x *= np.clip(np.minimum(t,t[::-1])/.004,0,1)[:,None]
        assert np.isfinite(x).all() and np.max(np.abs(x)) < .9
        print(f'{i*N/FS:6.3f}s  {name:16s}  RMS {10*np.log10(np.mean(x*x)):5.1f} dBFS')
    write(Path('Racktravox_145.wav'),FS,np.rint(32767*np.concatenate(clips)).astype('<i2'))

def check_filters():
    # Compare the per-sample trapezoidal update with the offline direct form.
    impulse = np.zeros(4096)
    impulse[0] = 1.
    err = 0.
    for f in F:
        for q in (.7071,2.5,4.,18.):
            g,k = np.tan(np.pi*f/FS), 1/q
            a = 1/(1+g*(g+k))
            b,c = g*a,g*g*a
            s1=s2=0.
            ys = []
            for u in impulse:
                v3 = u-s2
                v1 = a*s1+b*v3
                v2 = s2+b*s1+c*v3
                s1,s2 = 2*v1-s1,2*v2-s2
                ys.append([v2,v1*k,u-k*v1-v2])
            for kind,y in zip(('LP','BP','HP'),np.array(ys).T):
                err = max(err,np.max(abs(y-band(impulse,f,q,kind))))
    assert err < 1e-10
    print(f'120 fixed-filter checks at {FS} Hz, max abs error {err:.4g}')

if __name__ == '__main__':
    check_filters()
    audition()
