from PIL import Image,ImageFont,ImageDraw
from pathlib import Path
here=Path(__file__).resolve().parents[2]
with (here/'firmware/DialBridge/SettingText.h').open('w') as out:
    for name,text,size in [('control','车机控制',28),('nag','提醒抑制',18),('blink','自动转向灯',18),('traffic','红绿灯控制',18),('title','快捷设置',28),('battery','屏板电量',16),('charging','充电中',15),('external','外部供电',15),('discharging','使用电池',15),('absent','未接电池',15),('unknown','状态未知',15),('bluetooth','蓝牙',18),('mint','薄荷绿',15),('red','运动红',15),('amber','琥珀黄',15)]:
        font=ImageFont.truetype('C:/Windows/Fonts/msyhbd.ttc',size)
        w,h=int(font.getlength(text))+2,size+6
        im=Image.new('L',(w,h))
        ImageDraw.Draw(im).text((w//2,h//2),text,font=font,anchor='mm',fill=255)
        out.write('static const uint8_t '+name+'Data[]={'+','.join(map(str,im.tobytes()))+'};\n')
        out.write(f'static const Caption {name}Text={{{name}Data,{w},{h}}};\n')
