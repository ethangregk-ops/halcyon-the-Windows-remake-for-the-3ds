# The app edition's HOME Menu pictures and sound: Halcyon's own sunrise, drawn here. python3 src/app/mkart.py OUTDIR
import sys,struct,wave,math
from PIL import Image,ImageDraw,ImageFont
out=sys.argv[1]
def scene(w,h,s):
    W,H=w*4,h*4; im=Image.new('RGB',(W,H)); d=ImageDraw.Draw(im); hz=int(H*.66)
    for y in range(hz):
        k=y/hz; d.line((0,y,W,y),fill=tuple(int(a+(b-a)*k) for a,b in zip((40,40,90),(240,150,86))))
    r=int(min(W,H)*s); cx=W//2; d.ellipse((cx-r,hz-r,cx+r,hz+r),fill=(255,224,150)); d.rectangle((0,hz,W,H),fill=(40,56,96))
    for i in range(4):
        y=hz+int((H-hz)*(.18+.2*i)); n=int(r*(1-.2*i)); d.rectangle((cx-n,y,cx+n,y+max(4,H//70)),fill=(250,200,130))
    return im.resize((w,h),Image.LANCZOS)
ic=scene(48,48,.27); d=ImageDraw.Draw(ic); d.rectangle((0,0,47,47),outline=(24,28,60)); ic.save(out+'/icon.png')
b=Image.new('RGBA',(256,128),(0,0,0,0)); s=scene(232,104,.3); b.paste(s,(12,12)); d=ImageDraw.Draw(b); d.rectangle((11,11,244,116),outline=(24,28,60),width=2)
try: f=ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf',30); g=ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf',11)
except OSError: f=g=ImageFont.load_default()
d.text((128,40),'Halcyon',font=f,anchor='mm',fill=(255,255,255),stroke_width=2,stroke_fill=(30,34,74)); d.text((128,104),'app edition - demo',font=g,anchor='mm',fill=(255,236,200)); b.save(out+'/banner.png')
R=22050; n=int(R*1.6); a=bytearray()                          # three soft notes
for i in range(n):
    t=i/R; v=sum(math.sin(2*math.pi*fr*(t-s))*math.exp(-3.2*(t-s))*min(1,(t-s)*80) for s,fr in((0,392),(.18,523.25),(.36,659.25)) if t>=s); a+=struct.pack('<h',int(v*6500*min(1,(n-i)/2000)))*2
w=wave.open(out+'/banner.wav','wb'); w.setnchannels(2); w.setsampwidth(2); w.setframerate(R); w.writeframes(bytes(a)); w.close()
