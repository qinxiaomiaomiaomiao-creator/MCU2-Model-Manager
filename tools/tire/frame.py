"""frame.py RAW OUT: scales and places a car exactly like the car's own TrackMode.png (600 x 500)."""
import sys
from PIL import Image
W,H,WIDE,TOP,BOTTOM=600,500,286,90,418
raw=Image.open(sys.argv[1]).convert('RGBA'); im=raw.convert('RGBa')
x0,y0,x1,y1=raw.getchannel('A').point(lambda a:255 if a>=250 else 0).getbbox()
k=min(WIDE/(x1-x0),(BOTTOM-TOP)/(y1-y0)) # never wider or taller than the original, so the pressures stay clear
w,h=W/k,H/k; cx=(x0+x1)/2; bottom=y1+(H-BOTTOM)/k
if k>.5: print('low resolution',k)
box=(cx-w/2,bottom-h,cx+w/2,bottom)
pad=Image.new('RGBa',(im.width*3,im.height*3)); pad.paste(im,(im.width,im.height))
o=pad.resize((W,H),Image.LANCZOS,box=tuple(v+(im.width if i%2==0 else im.height) for i,v in enumerate(box))).convert('RGBA')
a=o.getchannel('A'); print(sys.argv[2].split('/')[-1],'scale %.3f'%k,'car',a.point(lambda v:255 if v>=250 else 0).getbbox(),'all',a.point(lambda v:255 if v>3 else 0).getbbox())
o.save(sys.argv[2],optimize=True)
