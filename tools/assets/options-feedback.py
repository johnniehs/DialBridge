# 生成控制页面反馈文字的四位透明度数据。
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

labels = {
    "Pending": "正在提交设置", "Verifying": "正在回读车机状态",
    "Enabled": "车机已确认开启", "Disabled": "车机已确认关闭",
    "OffOnly": "此项仅支持关闭", "Unknown": "等待车机返回状态",
    "Trust": "请先在第一页信任车机", "Park": "进入维护模式需要 P 挡",
    "Busy": "请求繁忙，请稍后再试", "Rejected": "车机拒绝了设置",
    "Unconfirmed": "车机未确认变更", "Expired": "请求超时，请重试",
    "CheckVehicle": "请在车机确认维护模式", "Unavailable": "当前无法操作",
}
font = ImageFont.truetype("C:/Windows/Fonts/msyhbd.ttc", 15)
output = Path(__file__).resolve().parents[2] / "firmware/DialBridge" / "OptionFeedbackArt.h"
with output.open("w", encoding="utf-8", newline="\n") as out:
    out.write("// 由 options-feedback.py 生成的操作反馈文字资源。\n")
    for name, caption in labels.items():
        width = (int(font.getlength(caption)) + 5) // 2 * 2
        im = Image.new("L", (width, 22))
        ImageDraw.Draw(im).text((width // 2, 11), caption, font=font, fill=255, anchor="mm")
        alpha = im.tobytes()
        data = [(a & 0xf0) | (b >> 4) for a, b in zip(alpha[::2], alpha[1::2])]
        out.write(f"static const uint8_t {name}Pixels[]={{\n")
        for offset in range(0, len(data), 32):
            out.write(",".join(map(str, data[offset:offset + 32])) + ",\n")
        out.write(f"}};\nstatic const auto {name}Image=noticeImage({name}Pixels,{width},22);\n")
    out.write("static const lv_img_dsc_t *noticeArt(OptionNotice n){\n  switch(n){\n")
    for name in labels:
        out.write(f"    case OptionNotice::{name}:return &{name}Image;\n")
    out.write("    default:return nullptr;\n  }\n}\n")
