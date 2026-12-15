"""为圆屏生成独立的签名升级文件。私钥只保存在当前用户的本机目录。"""
from pathlib import Path
from hashlib import sha256
import re, struct, sys
from cryptography.hazmat.primitives import hashes, serialization as ser
from cryptography.hazmat.primitives.asymmetric import ec

# 以脚本所在位置定位仓库，不依赖调用时的当前目录。
root = Path(__file__).resolve().parents[1]
# 私有工作目录位于仓库外，避免把签名材料随源码提交。
home = (root.parent / '.DialBridge-local').resolve()
if home.drive.upper() == 'C:':
    raise SystemExit('请将项目与签名工作目录放在非 C 盘')
# 签名私钥只在本地读取，不写入升级包。
keyfile = home / 'signing' / 'ota-p256.pem'
# 屏板的源文件目录，版本号和公钥均从这里读取。
fw = root / 'firmware' / 'DialBridge'
# 编译时嵌入屏板的验签公钥文件。
pub = fw / 'OtaPublicKey.h'
if sys.argv[1:] == ['--init']:
    if pub.exists() or keyfile.exists():
        raise SystemExit('密钥已存在，禁止覆盖')
    keyfile.parent.mkdir(parents=True, exist_ok=True)
    # 首次初始化时生成曲线密钥对，已有文件禁止覆盖。
    key = ec.generate_private_key(ec.SECP256R1())
    with keyfile.open('xb') as f:
        f.write(key.private_bytes(ser.Encoding.PEM, ser.PrivateFormat.PKCS8, ser.NoEncryption()))
else:
    # 正常打包只加载原有密钥，不能临时生成新密钥替代。
    key = ser.load_pem_private_key(keyfile.read_bytes(), None)
# 把公钥编码成二进制，供固件逐字节核对。
der = key.public_key().public_bytes(ser.Encoding.DER, ser.PublicFormat.SubjectPublicKeyInfo)
# 按固件头文件格式生成公钥文本，用于初始化或与现有内容比较。
header = '#pragma once\n// 升级验签公钥，不包含签名私钥。\nstatic constexpr unsigned char otaPublicKey[] = {' + ','.join(map(str,der)) + '};\n'
if sys.argv[1:] == ['--init']:
    pub.write_text(header, encoding='utf8')
    print('公钥已生成，私钥位置',keyfile)
    sys.exit()
if pub.read_text('utf8') != header:
    raise SystemExit('公钥不匹配')
# 从固件唯一版本定义读取数字，避免另行手填造成升级后版本不一致。
version = int(re.search(r'#define DIAL_VERSION (\d+)',(fw/'FirmwareVersion.h').read_text('utf8'))[1])
# 只读取应用镜像，不能使用包含分区表的整片镜像。
image = (home/'build-ide'/'DialBridge.ino.bin').read_bytes()
# 同时核对镜像大小、目标芯片、尾部摘要、公钥及固件版本。
if not (65536 <= len(image) <= 0x480000 and image[0]==233 and image[12:14]==b'\x09\x00' and
        image[23]==1 and image[32:36]==bytes.fromhex('3254cdab') and
        image[-32:]==sha256(image[:-32]).digest() and der in image and
        f'p4-live-v{version} '.encode() in image):
    raise SystemExit('不是本版完整的屏板应用镜像')
# 前 56 字节为签名覆盖的固定信息。签名使用标准编码，余下部分补零至 160 字节。
data=struct.pack('<16sII32s',b'DialBridge-S3-1',version,len(image),sha256(image).digest())
# 使用本地私钥签名，并在写文件前用对应公钥验签。
sig=key.sign(data,ec.ECDSA(hashes.SHA256()))
key.public_key().verify(sig,data,ec.ECDSA(hashes.SHA256()))
# 签名包先输出到仓库外，再由发布脚本独立验证和归档。
out=home/f'DialBridge-v{version}.ota.bin'
out.write_bytes((data+bytes([len(sig)])+sig).ljust(160,b'\0')+image)
print(out,sha256(out.read_bytes()).hexdigest())
