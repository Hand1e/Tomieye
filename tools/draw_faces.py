import math, sys
from PIL import Image, ImageDraw, ImageFilter, ImageFont

OUT = sys.argv[1]
S = 3                      # supersample
FACE = 480
W = (245, 248, 255)
BLUSH = (110, 110, 130)
FONT_CN = r"C:\Windows\Fonts\msyhbd.ttc"
FONT_EN = r"C:\Windows\Fonts\arialbd.ttf"

LX, RX, EY = 180, 300, 212   # eye centers (480 space)


class Face:
    def __init__(self):
        self.fg = Image.new("L", (FACE * S, FACE * S), 0)      # white line layer (mask)
        self.bl = Image.new("L", (FACE * S, FACE * S), 0)      # blush layer
        self.d = ImageDraw.Draw(self.fg)
        self.db = ImageDraw.Draw(self.bl)

    # ---------- primitives (480 space) ----------
    def poly(self, pts, w=7):
        p = [(x * S, y * S) for x, y in pts]
        self.d.line(p, fill=255, width=int(w * S), joint="curve")
        r = w * S / 2
        for x, y in (p[0], p[-1]):
            self.d.ellipse([x - r, y - r, x + r, y + r], fill=255)

    def ring(self, cx, cy, w=46, h=46, r=16, st=7):
        self.d.rounded_rectangle([(cx - w / 2) * S, (cy - h / 2) * S, (cx + w / 2) * S, (cy + h / 2) * S],
                                 radius=r * S, outline=255, width=int(st * S))

    def fill_rr(self, cx, cy, w, h, r):
        self.d.rounded_rectangle([(cx - w / 2) * S, (cy - h / 2) * S, (cx + w / 2) * S, (cy + h / 2) * S],
                                 radius=r * S, fill=255)

    def dot(self, cx, cy, r):
        self.d.ellipse([(cx - r) * S, (cy - r) * S, (cx + r) * S, (cy + r) * S], fill=255)

    def arc(self, cx, cy, w, h, a0, a1, st=7, n=40):
        pts = [(cx + w / 2 * math.cos(math.radians(a)), cy + h / 2 * math.sin(math.radians(a)))
               for a in [a0 + (a1 - a0) * i / n for i in range(n + 1)]]
        self.poly(pts, st)

    def happy(self, cx, cy, w=46, h=40, st=7):     # ^  (top half of ellipse)
        self.arc(cx, cy + h * 0.25, w, h, 180, 360, st)

    def smile_mouth(self, cx, cy, w=30, h=20, st=6):  # small ᴗ
        self.arc(cx, cy - h * 0.25, w, h, 0, 180, st)

    def line(self, cx, cy, w=44, st=7, tilt=0):
        dy = tilt
        self.poly([(cx - w / 2, cy - dy), (cx + w / 2, cy + dy)], st)

    def chevron(self, cx, cy, dir, w=30, h=36, st=7):   # dir=+1 '>' ; -1 '<'
        self.poly([(cx - dir * w / 2, cy - h / 2), (cx + dir * w / 2, cy), (cx - dir * w / 2, cy + h / 2)], st)

    def heart(self, cx, cy, s=2.3, st=6):
        pts = []
        for i in range(0, 361, 6):
            t = math.radians(i)
            x = 16 * math.sin(t) ** 3
            y = 13 * math.cos(t) - 5 * math.cos(2 * t) - 2 * math.cos(3 * t) - math.cos(4 * t)
            pts.append((cx + x * s * 0.62, cy - y * s * 0.62))
        self.poly(pts, st)

    def wave(self, cx, cy, w=46, amp=6, st=6):
        pts = [(cx - w / 2 + w * i / 40, cy + amp * math.sin(i / 40 * 2 * math.pi * 1.5)) for i in range(41)]
        self.poly(pts, st)

    def text(self, s, x, y, size, font=FONT_EN):
        f = ImageFont.truetype(font, int(size * S))
        self.d.text((x * S, y * S), s, font=f, fill=255, anchor="mm")

    def blush(self, cx, cy, w=34, h=14):
        self.db.ellipse([(cx - w / 2) * S, (cy - h / 2) * S, (cx + w / 2) * S, (cy + h / 2) * S], fill=255)

    # ---------- props ----------
    def sun(self, cx, cy):
        self.ring(cx, cy, 26, 26, 13, 5)
        for k in range(8):
            a = math.radians(k * 45)
            self.poly([(cx + 21 * math.cos(a), cy + 21 * math.sin(a)), (cx + 29 * math.cos(a), cy + 29 * math.sin(a))], 5)

    def umbrella(self, cx, cy):
        self.arc(cx, cy, 64, 52, 180, 360, 5)
        self.poly([(cx - 32, cy), (cx + 32, cy)], 5)
        self.poly([(cx, cy), (cx, cy + 30)], 5)
        self.arc(cx - 7, cy + 30, 14, 14, 0, 180, 5)
        for x in (-38, 40):
            self.poly([(cx + x, cy + 14), (cx + x - 4, cy + 24)], 4)

    def bell(self, cx, cy):
        pts = [(cx - 24, cy + 16), (cx - 18, cy + 8), (cx - 18, cy - 6)]
        pts += [(cx + 18 * math.cos(math.radians(a)), cy - 6 + 18 * math.sin(math.radians(a))) for a in range(180, 361, 10)]
        pts += [(cx + 18, cy + 8), (cx + 24, cy + 16), (cx - 24, cy + 16)]
        self.poly(pts, 5)
        self.dot(cx, cy + 23, 5)
        self.poly([(cx, cy - 24), (cx, cy - 28)], 5)
        for s in (-1, 1):
            self.arc(cx, cy - 4, 70, 56, 270 - s * 50 - 15, 270 - s * 50 + 15, 4)

    def monitor(self, cx, cy):
        self.ring(cx, cy, 64, 42, 6, 5)
        self.poly([(cx, cy + 21), (cx, cy + 30)], 5)
        self.poly([(cx - 14, cy + 31), (cx + 14, cy + 31)], 5)
        self.dot(cx + 22, cy - 20, 6)

    def render(self):
        glow = self.fg.filter(ImageFilter.GaussianBlur(6 * S)).point(lambda v: v * 0.35)
        blush = self.bl.filter(ImageFilter.GaussianBlur(3 * S))
        img = Image.new("RGB", (FACE * S, FACE * S), (0, 0, 0))
        img.paste(Image.new("RGB", img.size, (90, 140, 255)), (0, 0), glow)
        img.paste(Image.new("RGB", img.size, BLUSH), (0, 0), blush)
        img.paste(Image.new("RGB", img.size, W), (0, 0), self.fg)
        img = img.resize((FACE, FACE), Image.LANCZOS)
        # round screen mask + bezel
        m = Image.new("L", (FACE, FACE), 0)
        ImageDraw.Draw(m).ellipse([0, 0, FACE - 1, FACE - 1], fill=255)
        out = Image.new("RGB", (FACE + 24, FACE + 24), (34, 36, 40))
        ImageDraw.Draw(out).ellipse([2, 2, FACE + 21, FACE + 21], fill=(14, 14, 16))
        out.paste(img, (12, 12), m)
        return out


def default(f, look=(0, 0), sl=1.0, sr=1.0):
    f.ring(LX + look[0], EY + look[1], 46 * sl, 46 * sl, 16 * sl)
    f.ring(RX + look[0], EY + look[1], 46 * sr, 46 * sr, 16 * sr)


FACES = []
def face(name):
    def deco(fn):
        FACES.append((name, fn)); return fn
    return deco

@face("默认 · 注视")
def _(f): default(f)

@face("开心")
def _(f): f.happy(LX, EY); f.happy(RX, EY)

@face("大笑")
def _(f):
    f.happy(LX, EY - 6); f.happy(RX, EY - 6); f.smile_mouth(240, 270, 34, 26)

@face("害羞")
def _(f):
    f.happy(LX, EY); f.happy(RX, EY)
    f.blush(LX - 8, EY + 40); f.blush(RX + 8, EY + 40)

@face("眨眼 · 俏皮")
def _(f): f.ring(LX, EY); f.happy(RX, EY)

@face("用力 · 开心挤眼")
def _(f): f.chevron(LX, EY, +1); f.chevron(RX, EY, -1)

@face("惊讶")
def _(f):
    f.ring(LX, EY - 6, 58, 58, 22, 7); f.ring(RX, EY - 6, 58, 58, 22, 7)
    f.ring(240, 285, 22, 26, 11, 6)

@face("好奇 · 疑问")
def _(f):
    f.ring(LX, EY, 54, 54, 19); f.ring(RX, EY + 6, 38, 38, 13)
    f.text("?", 345, 150, 40)

@face("倾听")
def _(f):
    default(f)
    for k, s in ((1, 1), (2, 1), (1, -1), (2, -1)):
        x = (LX - 50 - 16 * k) if s > 0 else (RX + 50 + 16 * k)
        a0 = 150 if s > 0 else -30
        f.arc(x + (12 * k if s > 0 else -12 * k), EY, 28 * k, 34 * k, a0, a0 + 60, 5)

@face("思考中")
def _(f):
    default(f, look=(14, -14))
    for i in range(3): f.dot(212 + i * 28, 290, 6)

@face("处理中 · 加载")
def _(f):
    for cx in (LX, RX):
        f.arc(cx, EY, 46, 46, -60, 210, 7)

@face("犯困")
def _(f):
    for cx in (LX, RX):
        f.arc(cx, EY - 4, 46, 30, 0, 180, 7)
        f.line(cx, EY - 4, 50, 7)
    f.text("z", 330, 160, 30)

@face("睡着")
def _(f):
    f.line(LX, EY + 10, 44); f.line(RX, EY + 10, 44)
    f.text("z", 318, 168, 24); f.text("Z", 345, 135, 34)

@face("晕乎乎")
def _(f): f.wave(LX, EY); f.wave(RX, EY)

@face("喜欢 · 爱心眼")
def _(f): f.heart(LX, EY); f.heart(RX, EY)

@face("满足 · 平静")
def _(f):
    f.arc(LX, EY - 6, 44, 30, 20, 160, 7); f.arc(RX, EY - 6, 44, 30, 20, 160, 7)

@face("天气 · 晴")
def _(f): f.happy(LX, EY - 20); f.happy(RX, EY - 20); f.sun(240, 300)

@face("天气 · 下雨")
def _(f): default(f, look=(0, -16)); f.umbrella(240, 292)

@face("提醒 · 闹钟")
def _(f): default(f, look=(0, -16), sl=1.1, sr=1.1); f.bell(240, 298)

@face("电脑消息")
def _(f): default(f, look=(0, -16)); f.monitor(240, 300)


# ---------- sheet ----------
COLS = 5
cell = 300
pad_top = 90
rows = (len(FACES) + COLS - 1) // COLS
sheet = Image.new("RGB", (COLS * cell + 40, pad_top + rows * (cell + 50) + 20), (24, 25, 28))
ds = ImageDraw.Draw(sheet)
ds.text((30, 25), "NomiEyes 原创表情草图 v1  —  白色线稿 · 黑底 · 无嘴为主，道具放下半脸",
        font=ImageFont.truetype(FONT_CN, 30), fill=(230, 232, 240))
lab = ImageFont.truetype(FONT_CN, 22)
for i, (name, fn) in enumerate(FACES):
    f = Face(); fn(f)
    im = f.render().resize((cell - 40, cell - 40), Image.LANCZOS)
    x = 20 + (i % COLS) * cell + 20
    y = pad_top + (i // COLS) * (cell + 50)
    sheet.paste(im, (x, y))
    ds.text((x + (cell - 40) / 2, y + cell - 22), f"{i + 1}. {name}", font=lab, fill=(200, 204, 214), anchor="mm")
sheet.save(OUT)
print("saved", OUT, sheet.size)
