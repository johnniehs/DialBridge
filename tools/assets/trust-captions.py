"""为授权页生成只读字形与线条图标，运行时沿用当前皮肤色。"""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

# 按实际包围盒裁切文字，避免为大面积透明边距占用闪存。
def caption(text, size):
    font = ImageFont.truetype("C:/Windows/Fonts/msyhbd.ttc", size)
    im = Image.new("L", (420, 72))
    ImageDraw.Draw(im).text((210, 36), text, font=font, anchor="mm", fill=255)
    return im.crop(im.getbbox())

# 四倍采样后缩小，斜线和圆角在小尺寸屏幕上也能保持平滑。
def symbol(swap):
    im = Image.new("L", (400, 416))
    d = ImageDraw.Draw(im)
    def line(*points):
        d.line([(4*x,4*y) for x,y in points], fill=255, width=16, joint="curve")
    line((50,4),(72,13),(91,18),(90,51),(86,65),(78,78),(66,90),(50,99),
         (34,90),(22,78),(14,65),(10,51),(9,18),(28,13),(50,4),(53,5))
    if swap:
        line((25,40),(73,40),(60,27))
        line((75,60),(27,60),(40,73))
    else:
        line((25,50),(33,33),(67,33),(75,50))
        d.rounded_rectangle((96,188,304,260),20,outline=255,width=14)
        for x in (137,263):
            d.ellipse((x-9,214,x+9,232),255)
            d.rounded_rectangle((x-14,254,x+14,282),6,255)
    return im.resize((100,104),Image.Resampling.LANCZOS)

with (Path(__file__).resolve().parents[2]/"firmware/DialBridge/TrustCaptions.h").open("w",encoding="utf8") as out:
    out.write("// 由 trust-captions.py 生成的只读透明度数据。\n")
    items = {"shield":symbol(False),"swap":symbol(True)}
    for key,text,size in [
        ("title","信任当前车机",42),("change","切换信任设备",42),
        ("hint","授权后可使用车机控制",23),("replace","将替换最早授权的设备",23),
        ("accept","信任并授权",32),("confirm","确认切换",32),
        ("saving","正在授权",32),("retry","重试授权",32),("failed","授权未确认，请重试",23)]:
        items[key]=caption(text,size)
    for key,im in items.items():
        data=im.tobytes()
        out.write(f"static const uint8_t {key}Bytes[]={{\n")
        for i in range(0,len(data),32):
            out.write(",".join(map(str,data[i:i+32]))+",\n")
        out.write(f"}};\nstatic const Caption {key}={{{key}Bytes,{im.width},{im.height}}};\n")
