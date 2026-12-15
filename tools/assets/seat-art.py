# 生成座椅位图及四位透明度文字。
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont
here=Path(__file__).resolve().parents[2]
source=here/'assets/seat-side-six.png'
image=Image.open(source).convert('RGBA')
# 按可见区域裁剪，排除几乎透明的边缘。
image=image.crop(image.getchannel('A').point(lambda a:255 if a>32 else 0).getbbox())
image.thumbnail((144,194),Image.Resampling.LANCZOS)
tile=Image.new('RGBA',(144,194))
tile.alpha_composite(image,((144-image.width)//2,(194-image.height)//2))
black=Image.new('RGB',tile.size)
black.paste(tile,mask=tile.getchannel('A'))

def emit(out,name,data):
    out.write(f'static const uint8_t {name}[]={{\n')
    for i in range(0,len(data),32):out.write(','.join(map(str,data[i:i+32]))+',\n')
    out.write('};\n')
with (here/'firmware/DialBridge/SeatArt.h').open('w',encoding='utf-8',newline='\n') as out:
    out.write('// 由 seat-art.py 生成的座椅图像资源。\n')
    rgb=[]
    pixels = black.get_flattened_data() if hasattr(black, 'get_flattened_data') else black.getdata()
    for r,g,b in pixels:
        value=((r>>3)<<11)|((g>>2)<<5)|(b>>3)
        rgb.extend([value&255,value>>8])
    emit(out,'seatPixels',rgb)
    out.write('static const lv_img_dsc_t seatImage=seatImageDesc(seatPixels,144,194,LV_IMG_CF_TRUE_COLOR,2);\n')
    labels=[('passenger','副驾驶',23),('back','靠背',19),('tilt','腿托',19),('lift','高度',19),('track','前后',19),
        ('backUp','立起',18),('backDown','放倒',18),('tiltUp','抬起',18),('tiltDown','下压',18),
        ('liftUp','升高',18),('liftDown','降低',18),('trackBack','后移',18),('trackForward','前移',18),
        ('idle','按住调节 · 松开停止',16),('waiting','等待车机座椅状态',15),('unsupported','当前车机不支持座椅控制',15),
        ('noTemplate','未收到座椅报文',15),('holding','按住调节中 · 松开停止',15),('stopped','已发送停止',15),
        ('rejected','车机未执行本次调节',15),('unconfirmed','调节未确认 · 请重新按住',15),('trust','请先在第一页信任车机',15)]
    for name,text,size in labels:
        font=ImageFont.truetype('C:/Windows/Fonts/msyhbd.ttc',size)
        width=(int(font.getlength(text))+5)//2*2;height=size+8
        im=Image.new('L',(width,height));ImageDraw.Draw(im).text((width//2,height//2),text,font=font,fill=255,anchor='mm')
        alpha=im.tobytes();data=[(a&240)|(b>>4) for a,b in zip(alpha[::2],alpha[1::2])]
        emit(out,name+'Pixels',data)
        out.write(f'static const lv_img_dsc_t {name}Text=seatImageDesc({name}Pixels,{width},{height},LV_IMG_CF_ALPHA_4BIT,0);\n')
