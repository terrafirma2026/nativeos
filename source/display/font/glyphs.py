"""Generate the Native framebuffer font. Licence in ubuntu-font-licence.txt."""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont
data=bytearray()
glyphs=[]
# Hinted sizes for the compact controls, plus the 64 px master.
for size in (64,11,12,13,14):
    font=ImageFont.truetype('/usr/share/fonts/truetype/ubuntu/Ubuntu-M.ttf',size)
    for ch in [chr(x) for x in range(32,127)]+['°']:
        l,t,r,b=font.getbbox(ch,anchor='ls')
        im=Image.new('L',(r-l,b-t))
        ImageDraw.Draw(im).text((-l,-t),ch,font=font,fill=255,anchor='ls')
        glyphs.append((len(data),l,t,r-l,b-t,round(font.getlength(ch)*(1 if size==64 else 64))))
        data.extend(im.tobytes())
if any(not -128<=v<=127 for g in glyphs for v in g[1:5]) or any(not 0<=g[5]<=32767 for g in glyphs):
    raise ValueError("Glyph metrics exceed the framebuffer format")
# Hinted letters keep their direct byte offsets. The master uses one index
# per scanline, so repeated blank space and stems share immutable bytes.
master,rows,faces=bytearray(),[],[]
base=glyphs[96][0]
for i,(at,left,top,w,h,advance) in enumerate(glyphs):
    offset=at-base if i>=96 else len(rows)
    faces.append((offset,left,top,w,h,advance))
    if i>=96:continue
    for start in range(at,at+w*h,w):
        row=data[start:start+w]
        pos=master.find(row)
        while pos>=0 and pos%2:pos=master.find(row,pos+1)
        if pos<0:
            if len(master)%2:master.append(0)
            overlap=w&~1
            while overlap and not master.endswith(row[:overlap]):overlap-=2
            pos=len(master)-overlap
            master.extend(row[overlap:])
        if pos>131070 or master[pos:pos+w]!=row:raise ValueError("Invalid master row")
        rows.append(pos//2)
if max(g[0] for g in faces)>65535:raise ValueError("Font index too large")

def table(name,values):
    print('static const unsigned '+name+'[]={',file=f)
    for i in range(0,len(values),32):print(','.join(map(str,values[i:i+32]))+',',file=f)
    print('};',file=f)

with Path(__file__).with_name('glyphs.h').open('w',newline='\n') as f:
    print('// Ubuntu Medium, Canonical Ltd. See ubuntu-font-licence.txt.',file=f)
    print('typedef struct {unsigned short at; signed char left,top,w,h; short advance;} Glyph;',file=f)
    print('static const Glyph glyphs[]={',file=f)
    for g in faces:print('{'+','.join(map(str,g))+'},',file=f)
    print('};',file=f)
    table('short glyph_rows',rows)
    table('char master_ink',master)
    table('char hinted_ink',data[base:])
