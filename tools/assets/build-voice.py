"""把用户提供的录音离线转换为屏板播放格式，固件无需文件系统和解码器。"""
from pathlib import Path
import subprocess,sys
source=Path(sys.argv[1]) if len(sys.argv)>1 else Path(__file__).resolve().parents[2]/'assets/audio'
target=Path(__file__).resolve().parents[2]/'firmware/DialBridge'/'VoiceData.cpp'
with target.open('w',encoding='utf8',newline='\n') as f:
    f.write('// 由语音转换脚本生成，双声道十六位采样，常量保存在闪存。\n#include <stdint.h>\n')
    for name,label in [('蓝牙连接中','connecting'),('蓝牙已连接','connected')]:
        data=subprocess.check_output(['ffmpeg','-v','error','-i',str(source/(name+'.wav')),'-ar','16000','-ac','2','-f','s16le','-'])
        assert len(data)%4==0 and 32000<len(data)<160000
        print(name,len(data))
        f.write(f'// {name}录音及其有效字节数。\nalignas(4) extern const uint8_t {label}Voice[]={{\n')
        for i in range(0,len(data),32):
            f.write(','.join(map(str,data[i:i+32]))+',\n')
        f.write(f'}};\nextern const unsigned {label}Size=sizeof({label}Voice);\n')
