"""把离线网页压缩到闪存中，无需文件系统分区。"""
import gzip
from pathlib import Path

root = Path(__file__).resolve().parents[2]
data = gzip.compress((root/'assets/web/portal.html').read_bytes(), compresslevel=9, mtime=0)
lines = [','.join(map(str,data[i:i+24]))+',' for i in range(0,len(data),24)]
(root/'firmware/DialBridge/PortalPage.h').write_text(
    '// 由网页构建脚本生成，请修改源网页后重新生成。\n#pragma once\nstatic const unsigned char portalPage[] PROGMEM = {\n'
    + '\n'.join(lines) + '\n};\n',encoding='utf8')
print(len(data))
