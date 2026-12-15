"""从同一次 Arduino 编译生成 USB 全量镜像和签名 OTA 包。只在两者校验通过后发布目录。"""
import re
import struct
import subprocess
import sys
from hashlib import sha256
from pathlib import Path
from tempfile import TemporaryDirectory

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec


def require(condition, message):
    """发布检查不使用断言，避免优化模式跳过校验。"""
    if not condition:
        raise SystemExit(message)


def main():
    """只打包当前版本，拒绝覆盖已归档的同版固件。"""
    root = Path(__file__).resolve().parents[1]
    local = root.parent / '.DialBridge-local'
    build = local / 'build-ide'
    source = root / 'firmware' / 'DialBridge'
    releases = root / 'releases'
    # 解析真实路径后再检查盘符，避免链接将构建和签名文件引到系统盘。
    for path in (root, local, build, releases):
        require(path.resolve().drive.upper() != 'C:', '工作目录不能位于 C 盘')
    version = int(re.search(r'^#define DIAL_VERSION (\d+)$',
                            (source / 'FirmwareVersion.h').read_text('utf8'), re.M)[1])
    # 每个版本只生成一次，避免同名固件对应多组不同的摘要。
    target = releases / f'v{version}'
    require(not target.exists(), '此版本已经归档，请先递增版本号')
    for path in (*source.glob('*.h'), *source.glob('*.cpp')):
        copied = (build / 'sketch' / path.name).read_bytes().replace(b'\r\n', b'\n')
        # 编译器在文件开头插入原始路径行号，比较时只去掉这一行。
        copied = re.sub(br'^#line 1 "[^\n]+"\n', b'', copied)
        require(path.read_bytes().replace(b'\r\n', b'\n') == copied,
                f'构建与源码不一致，请重新编译 {path.name}')

    # 全量镜像从零地址写入，按此屏板的四个固定偏移逐段复核。
    image = (build / 'DialBridge.ino.merged.bin').read_bytes()
    require(len(image) == 32 * 1024 * 1024, '全量镜像应为 32 MiB')
    parts = [(0, 'DialBridge.ino.bootloader.bin'), (0x8000, 'DialBridge.ino.partitions.bin'),
             (0xe000, 'boot_app0.bin'), (0x10000, 'DialBridge.ino.bin')]
    end = 0
    for offset, name in parts:
        data = (build / name).read_bytes()
        require(data and offset >= end and image[end:offset] == b'\xff' * (offset-end)
                and image[offset:offset+len(data)] == data, f'全量镜像分段不匹配 {name}')
        end = offset + len(data)
    require(image.count(b'\xff', end) == len(image)-end, '应用尾部存在非空数据')
    # 从已核验的应用偏移截取正文，升级包中不包含引导程序或分区表。
    app = image[0x10000:end]
    stem = f'DialBridge-v{version}'
    subprocess.run([sys.executable, '-B', str(root / 'tools' / 'sign-ota.py')], check=True)
    ota = (local / (stem + '.ota.bin')).read_bytes()
    # 按屏板约定的小端顺序重建签名内容，核对型号、版本、应用长度和摘要。
    header = struct.pack('<16sII32s', b'DialBridge-S3-1', version, len(app), sha256(app).digest())
    require(ota[:56] == header and ota[160:] == app and 0 < ota[56] <= 72,
            '升级包版本、摘要或应用内容不一致')
    # 用编译进屏板的公开密钥独立验签，不把私钥复制到发布目录。
    public = (source / 'OtaPublicKey.h').read_text('utf8')
    der = bytes(map(int, re.search(r'\{([0-9,]+)\}', public)[1].split(',')))
    serialization.load_der_public_key(der).verify(ota[57:57+ota[56]], header, ec.ECDSA(hashes.SHA256()))
    releases.mkdir(exist_ok=True)
    # 在同一磁盘的临时目录写入并回读两种文件，全部成功后再整体改名。
    with TemporaryDirectory(dir=releases) as temp:
        folder = Path(temp) / target.name
        folder.mkdir()
        sums = []
        for suffix, payload in (('.full.bin', image), ('.ota.bin', ota)):
            file = folder / (stem + suffix)
            file.write_bytes(payload)
            require(file.read_bytes() == payload, f'写入校验失败 {file.name}')
            # 校验清单对下载文件整体计算摘要，区别于签名头中的应用摘要。
            sums.append(f'{sha256(payload).hexdigest()}  {file.name}\n')
        (folder / 'SHA256SUMS').write_bytes(''.join(sums).encode('ascii'))
        folder.rename(target)
    print(target)


if __name__ == '__main__':
    main()
