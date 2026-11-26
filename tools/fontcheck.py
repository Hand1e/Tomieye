import re, sys
from PIL import Image
def load(path):
    s=open(path,encoding='utf-8').read()
    bm=[int(x,16) for x in re.findall(r'0x([0-9a-f]{2})', s.split('_bitmap[] = {')[1].split('};')[0])]
    gl=[tuple(int(v) for v in m) for m in re.findall(r'bitmap_index = (\d+), .adv_w = (\d+), .box_w = (\d+), .box_h = (\d+), .ofs_x = (-?\d+), .ofs_y = (-?\d+)', s)]
    cm=[tuple(int(v) for v in m) for m in re.findall(r'range_start = (\d+), .range_length = (\d+), .glyph_id_start = (\d+)', s)]
    lh=int(re.search(r'line_height = (\d+)',s).group(1)); base=int(re.search(r'base_line = (\d+)',s).group(1))
    return bm,gl,cm,lh,base
def render(path, txt, out):
    bm,gl,cm,lh,base=load(path)
    W=sum(gl[next(g+ord(c)-a for a,n,g in cm if a<=ord(c)<a+n)][1]//16 for c in txt)+10
    im=Image.new('L',(W,lh),0); x=0
    for c in txt:
        gid=next(g+ord(c)-a for a,n,g in cm if a<=ord(c)<a+n)
        bi,adv,w,h,ox,oy=gl[gid]
        y0=lh-base-h-oy
        for i in range(w*h):
            byte=bm[bi+i//2]; v=(byte>>4) if i%2==0 else (byte&15)
            if v: im.putpixel((x+ox+i%w, y0+i//w), v*17)
        x+=adv//16
    im.save(out)
render(sys.argv[1]+'/font_nf_time.c','16:24-09','fc_time.png')
render(sys.argv[1]+'/font_nf_mono15.c','LOW 09° · HIGH 15° shanghai','fc_mono.png')
print('ok')
