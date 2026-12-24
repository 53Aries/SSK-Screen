"""Dev helper: puts several pictures on one sheet.   python tools/sheet.py OUT.png IN.png...   (needs Pillow)"""
import sys
from PIL import Image
out,*fs=sys.argv[1:]
ims=[Image.open(f).convert("RGB") for f in fs]
W=1650; x=y=h=0; pos=[]
for i in ims:
    if x+i.width>W: x=0; y+=h+10; h=0
    pos.append((x,y)); x+=i.width+10; h=max(h,i.height)
s=Image.new("RGB",(W,y+h),(90,40,120))
for i,p in zip(ims,pos): s.paste(i,p)
s.save(out)
