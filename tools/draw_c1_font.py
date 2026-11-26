import sys, random
sys.argv = [sys.argv[0], "x"] + sys.argv[1:]
OUT = sys.argv[2]
exec(open(__file__.replace("draw_c1_font.py", "draw_cyber.py"), encoding="utf-8").read().split("SEC = 37")[0])
from PIL import Image, ImageDraw, ImageFont, ImageChops
BAHN=r"C:/Users/tahan/.workbuddy/plugins/marketplaces/codebuddy-plugins-official/external_plugins/canvas-design/canvas-fonts/Tektur-Medium.ttf"; MONO=r"C:/Users/tahan/.workbuddy/plugins/marketplaces/codebuddy-plugins-official/external_plugins/canvas-design/canvas-fonts/JetBrainsMono-Regular.ttf"; MONOB=r"C:/Users/tahan/.workbuddy/plugins/marketplaces/codebuddy-plugins-official/external_plugins/canvas-design/canvas-fonts/JetBrainsMono-Bold.ttf"

INK = (10, 10, 10)


def c1(top, topcol, band_on, timestr, glitch, bar_n, bar_col, bar_lbl, tag, tagcol, l1, l1c, l2, bottom):
    c = C((6, 4, 12))
    y0, y1 = 108 * S, 134 * S
    bandcol = YL if band_on else dim(YL, 0.35)
    band = Image.new("RGB", (F * S, F * S), (0, 0, 0))
    bd = ImageDraw.Draw(band)
    bd.rectangle([0, y0, F * S, y1], fill=bandcol)
    for k in range(-20, 60):
        x = k * 22 * S
        bd.polygon([(x, y1), (x + 11 * S, y1), (x + 37 * S, y0), (x + 26 * S, y0)], fill=INK)
    mask = Image.new("L", band.size, 0)
    ImageDraw.Draw(mask).rectangle([0, y0, F * S, y1], fill=255)
    c.im.paste(band, (0, 0), mask)
    c.rect(170, 104, 310, 138, bandcol)
    c.post.append(("WED 11.25", 240, 122, 22, INK, BAHN))
    # time
    lay = Image.new("RGB", (F * S, F * S), (0, 0, 0))
    ld = ImageDraw.Draw(lay)
    f = ImageFont.truetype(BAHN, 128 * S)
    off = 9 if glitch == 2 else 5
    for dx, col in ((-off, MG), (off, CY), (0, WH)):
        ld.text(((240 + dx) * S, 212 * S), timestr, font=f, fill=col, anchor="mm")
    strips = ((178, 7, 14), (205, 4, -10), (236, 6, 8))
    if glitch == 2:
        strips = ((160, 12, -26), (184, 5, 30), (200, 14, 18), (226, 4, -34), (240, 9, 22))
    for (sy, h, sh) in strips:
        strip = lay.crop((0, sy * S, F * S, (sy + h) * S))
        lay.paste((0, 0, 0), (0, sy * S, F * S, (sy + h) * S))
        lay.paste(strip, (sh * S, sy * S))
    if glitch == 2:
        for (yy, xx, ww) in ((172, 90, 60), (250, 300, 80), (196, 330, 40)):
            ld.rectangle([xx * S, yy * S, (xx + ww) * S, (yy + 3) * S], fill=random.choice((CY, MG)))
    c.im = ImageChops.lighter(c.im, lay)
    c.d = ImageDraw.Draw(c.im)
    # bar
    for i in range(30):
        c.rect(120 + i * 8, 284, 124 + i * 8, 292, bar_col if i < bar_n else dim(bar_col, 0.18))
    c.text(bar_lbl, 384, 288, 13, bar_col, MONOB)
    # tag
    c.rect(132, 312, 222, 360, tagcol)
    c.post.append((tag, 177, 337, 32 if len(tag) <= 4 else 24, INK, BAHN))
    c.text(l1, 236, 324, 18, l1c, MONOB, "lm")
    c.text(l2, 236, 348, 15, dim(CY, 0.65), MONO, "lm")
    c.text(bottom, 240, 386, 15, dim(WH, 0.65), MONO)
    c.text(top, 240, 74, 13, topcol, MONOB)
    return c.render(1.0, scan=True)


random.seed(3)
OPTS = [
    ("① 正常 · 多云", lambda: c1("// NET LINK OK", dim(CY, 0.7), True, "16:24", 1, 6, MG, "P20%",
                                "12°C", YL, "CLOUDY", CY, "SHANGHAI", "LOW 09°  ·  HIGH 15°")),
    ("② 降水概率高 ≥60% · 条变黄", lambda: c1("// NET LINK OK", dim(CY, 0.7), True, "08:05", 1, 24, YL, "P80%",
                                         "17°C", YL, "RAIN", YL, "SHANGHAI", "LOW 14°  ·  HIGH 19°")),
    ("③ 故障抖动瞬间 · 每 20~40s 一次 0.3s", lambda: c1("// NET LINK OK", dim(CY, 0.7), True, "16:24", 2, 6, MG, "P20%",
                                                "12°C", YL, "CLOUDY", CY, "SHANGHAI", "LOW 09°  ·  HIGH 15°")),
    ("④ 断网 · 时间仍走 RTC，天气保留上次", lambda: c1("// NET LINK LOST", MG, False, "16:24", 1, 6, dim(MG, 0.5), "P20%",
                                                "12°C", dim(YL, 0.45), "OFFLINE", MG, "LAST 15:54", "RECONNECTING ...")),
    ("⑤ 配网模式", lambda: c1("// SETUP MODE", YL, False, "16:24", 1, 0, CY, "----",
                           "WIFI", CY, "NomiEyes-3A7F", CY, "-> 192.168.4.1", "CONNECT PHONE TO HOTSPOT")),
    ("⑥ 未获取到天气", lambda: c1("// NET LINK OK", dim(CY, 0.7), True, "16:24", 1, 0, dim(MG, 0.6), "P--",
                              "--°C", dim(YL, 0.45), "SYNCING", CY, "LOCATING ...", "LOW --°  ·  HIGH --°")),
]
cell = 520
sheet = Image.new("RGB", (3 * cell + 40, 90 + 2 * (cell + 50)), (20, 21, 24))
ds = ImageDraw.Draw(sheet)
ds.text((30, 28), "时钟/天气页 · C1 霓虹故障 细化（各状态）", font=ImageFont.truetype(CN, 30), fill=(230, 232, 240))
lab = ImageFont.truetype(CN, 22)
for i, (name, fn) in enumerate(OPTS):
    im = fn().resize((cell - 20, cell - 20), Image.LANCZOS)
    x = 20 + (i % 3) * cell + 10
    y = 90 + (i // 3) * (cell + 50)
    sheet.paste(im, (x, y))
    ds.text((x + (cell - 20) / 2, y + cell + 8), name, font=lab, fill=(200, 204, 214), anchor="mm")
sheet.save(sys.argv[2])
print("saved")
