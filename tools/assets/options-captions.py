"""生成车机控制页面的文字透明度数据。"""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

labels = [
    ("heading", "车机设置", 26), ("heat", "电池预热", 20),
    ("summon", "无限距离召唤", 20), ("restart", "TLSSC 免重启", 19),
    ("monitor", "关闭驾驶员监测", 19), ("strobe", "远光爆闪", 20),
    ("smartShift", "智能换挡", 20), ("service", "进入维护模式", 21),
]
output = Path(__file__).resolve().parents[2] / "firmware/DialBridge" / "OptionsCaptions.h"
with output.open("w", encoding="utf-8", newline="\n") as out:
    out.write("// 由 options-captions.py 生成；只读的八位透明度资源。\n")
    for name, text, size in labels:
        font = ImageFont.truetype("C:/Windows/Fonts/msyhbd.ttc", size)
        width, height = int(font.getlength(text)) + 4, size + 8
        im = Image.new("L", (width, height))
        ImageDraw.Draw(im).text((width // 2, height // 2), text, font=font, anchor="mm", fill=255)
        data = im.tobytes()
        out.write(f"static const uint8_t {name}Alpha[]={{\n")
        for i in range(0, len(data), 32):
            out.write(",".join(map(str, data[i:i+32])) + ",\n")
        out.write(f"}};\nstatic const quick::Caption {name}={{{name}Alpha,{width},{height}}};\n")
