"""预先计算极简仪表的径向色阶，避免指针刷新时逐点开方。"""
from pathlib import Path
from math import sqrt

# 半径平方每增加二百五十六进入下一级。按四乘四矩阵交错取整减少色带。
order = (0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5)
base = (1,2,1)
palette = ((5,12,7),(23,18,4))
with (Path(__file__).resolve().parents[2]/'firmware/DialBridge'/'DialColors.h').open('w',encoding='utf8') as out:
    out.write('// 由 dial-colors.py 生成。依次为冷灰、橙红的十六位颜色表，放在闪存中。\n')
    out.write('static const uint16_t dialColors[2][112][16] = {\n')
    for color in palette:
        out.write('{\n')
        for i in range(112):
            t = max(0,min(1,(sqrt((i+96.5)*256)-158)/71))
            strength = 1-0.4*t*t*(3-2*t)
            pixels=[]
            for level in order:
                r,g,b = [int(start+(end-start)*strength+(level+.5)/16)
                         for start,end in zip(base,color)]
                pixels.append(str((r<<11)|(g<<5)|b))
            out.write('{'+','.join(pixels)+'},\n')
        out.write('},\n')
    out.write('};\n')
