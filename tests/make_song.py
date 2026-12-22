# A made-up multitrack for the benchmark: make_song.py <folder> <seconds> <sample rate>
import numpy as np, wave, sys, os
out=sys.argv[1]; dur=int(sys.argv[2]); sr=int(sys.argv[3]); os.makedirs(out,exist_ok=True)
rng=np.random.default_rng(1); n=dur*sr; t=np.arange(n)/sr
def w(name,x,ch=2):
    x=(np.clip(x,-1,1)*8388607).astype(np.int32); 
    if ch==2: x=np.repeat(x[:,None],2,axis=1).ravel()
    b=x.astype('<i4').view(np.uint8).reshape(-1,4)[:,:3].tobytes()
    with wave.open(f'{out}/{name}.wav','wb') as f: f.setnchannels(ch); f.setsampwidth(3); f.setframerate(sr); f.writeframes(b)
beat=60/120
c=np.zeros(n); 
for k in range(int(dur/beat)):
    s=int(k*beat*sr); e=min(n,s+int(.02*sr)); f=1600 if k%4==0 else 1000
    c[s:e]+=(0.8 if k%4==0 else .5)*np.sin(2*np.pi*f*t[:e-s])*np.exp(-200*t[:e-s])
w('01 Click',c,1)
g=np.zeros(n)
for k in range(0,int(dur/16)):
    s=int((k*16+12)*sr); e=min(n,s+sr); g[s:e]=0.4*np.sin(2*np.pi*300*t[:e-s])*np.exp(-3*t[:e-s])
w('02 Guida',g,1)
for i,nm in enumerate(['Drums','Perc','Bass','EG1','EG2','AG','Keys','Synth','Strings','BGV','Loop','FX','Piano','Organ']):
    env=0.25+0.25*np.sin(2*np.pi*(0.05+0.01*i)*t)
    x=env*(0.6*np.sin(2*np.pi*(80+60*i)*t)+0.3*rng.standard_normal(n)*0.3)
    w('%02d %s'%(i+3,nm),x)
