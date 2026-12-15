from pathlib import Path
from PIL import Image, ImageDraw, ImageFont, ImageOps

here = Path(__file__).resolve().parents[2]
source = Image.open(here / "assets/C-mint-open-arc-v2.png").convert("RGB")
resample = Image.Resampling.LANCZOS
out = (here / "firmware/DialBridge/Artwork.h").open("w", encoding="ascii")

def emit(name, data):
    out.write("static const uint8_t " + name + "[]={\n")
    for i in range(0, len(data), 48):
        out.write(",".join(map(str, data[i:i+48])) + ",\n")
    out.write("};\n")

def template(suffix="", accent=None):
    # 保留选定方案的静态背景。
    # 车速、进度弧、挡位与时间由屏板实时绘制。
    face = Image.new("RGB", (862, 862))
    def patch(box, xshift=0, themed=True):
        tile=source.crop(box)
        if accent and box==(223,502,651,613):
            tile=ImageOps.grayscale(tile).convert("RGB")
        if themed and accent:
            # 用亮度表示覆盖率，保留抗锯齿边缘。
            coverage=tile.convert("L")
            tile=ImageOps.colorize(coverage,black=(0,0,0),white=accent,whitepoint=225)
        face.paste(tile, (box[0]-9+xshift,box[1]-9))
    # 主仪表刻度，实时弧线在屏板上绘制。
    for box in [(65,550,93,587),(142,222,186,254),(416,75,475,107),
                (692,222,751,253),(777,554,836,585)]:
        patch(box)
    for box in [(236,157,291,201),(497,157,567,199),(466,150,472,205),(206,219,684,225),
                (150,459,278,466),(632,458,755,466),(223,502,651,613),
                (168,618,714,624),(162,638,208,685),(385,638,392,688),(547,638,554,688)]:
        patch(box, themed=box!=(223,502,651,613))
    patch((199,712,683,719))
    scaled=face.resize((466,466),resample).quantize(colors=256)
    palette=scaled.getpalette()
    lut=bytearray()
    for i in range(256):
        r,g,b=palette[3*i:3*i+3];lut.extend((b,g,r,255))
    emit("mainFace"+suffix, lut+scaled.tobytes())

template()
for suffix, accent in [("Red",(255,64,83)),("Amber",(255,202,56))]:
    template(suffix,accent)
# 使用透明度蒙版，图标颜色可以跟随状态变化。
for name,box in [('lane',(414,645,465,683)),('wheel',(578,639,627,686))]:
    icon=source.crop(box).resize((25,23),resample).getchannel('G')
    emit(name+'Pixels',icon.tobytes())
font=ImageFont.truetype('C:/Windows/Fonts/msyh.ttc',12)
for name,txt in [('peak','峰值'),('avg','平均'),('high','电池高'),('low','电池低'),('outside','车外')]:
    im=Image.new('L',(40,16));ImageDraw.Draw(im).text((20,8),txt,font=font,fill=255,anchor='mm')
    emit(name+'Pixels',im.tobytes())
font=ImageFont.truetype('C:/Windows/Fonts/segoeuib.ttf',114)
for n in range(10):
    im=Image.new('L',(69,105));ImageDraw.Draw(im).text((34,52),str(n),font=font,fill=255,anchor='mm')
    emit('digit'+str(n),im.tobytes())
out.write('static const uint8_t* digits[]={'+','.join('digit'+str(n) for n in range(10))+'};\n')




