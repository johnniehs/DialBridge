<p align="center">
  <img src="docs/ui/minimal-drive.gif" alt="极简仪表从 P 挡切换到 D 挡，加速至 98 km/h，底部显示 72% 电量" width="46%">
  <img src="docs/ui/main-red-drive.gif" alt="红色主仪表从 P 挡切换到 D 挡，加速至 98 km/h，起步后显示动态车道线" width="46%">
</p>

# DialBridge · 小圆表

**DialBridge 将特斯拉的辅助仪表与 P4-3CAN 的常用控制功能集成在一块 1.75 英寸圆形触摸屏上。**

在使用 P4-3CAN 扩展特斯拉增强版自动辅助驾驶（EAP）等功能时，调整设置通常需要先用手机连接 P4-3CAN 的 Wi-Fi 热点，再打开网页逐项操作。有了小圆表，车主可以直接在屏幕上查看车速、挡位等车辆信息，停车后轻触屏幕即可调整常用设置，无需反复切换手机网络。

将 DialBridge 固件刷入微雪 **ESP32-S3-Touch-AMOLED-1.75C** 圆屏开发板，首次连接时在屏板上确认授权。此后，屏板开机便会通过低功耗蓝牙（BLE）自动连接附近已授权的 P4-3CAN，读取车辆数据。

[在天猫查看微雪圆屏开发板](https://detail.tmall.com/item.htm?id=1011564071271)

DialBridge 基于 Arduino 开发，使用 LVGL 在 466 × 466 像素的 AMOLED 屏幕上绘制仪表界面。车辆数据由 P4-3CAN 提供，屏板无需直接接入车辆 CAN 总线。

> [!IMPORTANT]
> **P4-3CAN 必须先刷入原作者提供的 P4can-No-Reboot 固件，屏板才能通过 BLE 获取车机数据。**
>
> 原作者仓库：[https://github.com/baicyber/P4can-No-Reboot](https://github.com/baicyber/P4can-No-Reboot)
>
> 本仓库的 DialBridge 固件仅供 ESP32-S3 屏板使用。请根据各自的板型分别烧录，切勿混刷。获取实时车辆读数还需要 P4-3CAN 接入车辆并收到有效 CAN 数据。

本仓库只维护屏板端。P4-3CAN 固件、桌面模拟器和台架测试记录另行管理。界面读数仅供辅助参考，数据是否可用取决于 P4-3CAN 的固件版本、车辆和当前总线状态。

## v87 固件下载

本版修正部分车型车辆电量长期停在同一数值的问题，主仪表和极简仪表优先使用电池管理系统的读数。遇到蓝牙断联或异常重启，可用手机查看并导出记录。详见[查看和导出运行日志](#查看和导出运行日志)。

| 使用场景 | 文件 | 操作 |
| --- | --- | --- |
| 已有「升级」页，日常更新 | [DialBridge-v87.ota.bin](releases/v87/DialBridge-v87.ota.bin) | 手机或电脑连接屏板热点，在网页上传，保留本地设置 |
| 新板、恢复安装或从无升级页的版本迁移 | [DialBridge-v87.full.bin](releases/v87/DialBridge-v87.full.bin) | USB 写入地址 `0x0`，**覆盖整片 32 MiB Flash，清除信任记录、热点密码和个人设置** |
| 文件完整性核对 | [SHA256SUMS](releases/v87/SHA256SUMS) | 对照对应文件的 SHA-256，两个包不可混用 |

只需选择一种安装方式。点击文件页的下载按钮保存原始二进制文件。仓库中的旧版本保留原始归档，自 v83 起每版同时提供两种固件。这里的版本指屏板，和 P4-3CAN 固件独立。

## 系统架构

![ESP32-S3 屏板通过 BLE 连接 P4-3CAN，P4-3CAN 通过 CAN 连接车辆](docs/dashboard-ble-can.svg)

P4-3CAN 从车辆 CAN 总线读取数据，ESP32-S3 屏板通过 BLE 获取并显示这些数据。

## 界面预览

顶部两段动画均从 P 挡切换到 D 挡，停在 0 km/h 后逐步加速至 98 km/h。预览使用模拟数据，72% 电量仅演示布局。截图由本版 LVGL 和内置网页使用模拟数据渲染，点开可看原尺寸。

### 仪表与皮肤

| 主仪表 · 停车 | 主仪表 · 行驶 | 四轮胎压（示例数据） |
| :---: | :---: | :---: |
| ![停车侧视图](docs/ui/park.png) | ![车尾与虚线](docs/ui/drive.png) | ![胎压与前后电机功率](docs/ui/trip.png) |
| **设置** | **红色皮肤** | **琥珀色皮肤** |
| ![亮度、音量与皮肤](docs/ui/settings.png) | ![红色主仪表](docs/ui/red.png) | ![琥珀色主仪表](docs/ui/amber.png) |

### 车机控制

| 控制与 CAN 状态 | 功能设置 | 副驾驶座椅 |
| :---: | :---: | :---: |
| ![车机控制首页](docs/ui/control.png) | ![六项设置与维护模式](docs/ui/options.png) | ![靠背、高度与前后调节](docs/ui/seat.png) |

### 手机网页

手机连接屏板热点 `DialBridge-XXXX` 后，用浏览器打开 **[http://192.168.8.1/](http://192.168.8.1/)**。网页和屏板画面中的车机简称均指 P4-3CAN。详见下方「连接屏板 WiFi 与校时」。

| 系统概览 | P4-3CAN 诊断 | 时间校准 |
| :---: | :---: | :---: |
| ![系统概览](docs/ui/portal-0.png) | ![运行诊断](docs/ui/portal-1.png) | ![同步手机时间](docs/ui/portal-2.png) |

## 从哪里开始

| 路径 | 用途 |
| --- | --- |
| [开发要求](AGENTS.md) | 代码命名、中文注释、资源管理、回归测试和固件发布规范 |
| [firmware/DialBridge/DialBridge.ino](firmware/DialBridge/DialBridge.ino) | Arduino 入口，初始化屏幕、触摸、电源、音频和 BLE，调度界面刷新 |
| [firmware/DialBridge](firmware/DialBridge/) | 通信、数据解析、界面、按键、语音、网页服务及已生成的资源 |
| [libraries](libraries/) | 随仓库固定的编译库及 LVGL 配置 |
| [assets](assets/) | 仪表和座椅图源、两段提示音、诊断网页源文件 |
| [docs/ui](docs/ui/) | 本页引用的完整界面与演示动画 |
| [tools/assets](tools/assets/) | 修改素材后重新生成固件资源的脚本 |
| [releases/v87](releases/v87/) | 对应本版的 USB 全量镜像、签名 OTA 包和校验文件 |
| [build-release.cmd](build-release.cmd) | 一键编译并生成两种发布固件 |
| [tools/package-release.py](tools/package-release.py) | 校验全量镜像、调用签名脚本、核对应用内容并归档 |
| [build-arduino.cmd](build-arduino.cmd) | Windows 编译入口，指定开发板参数和项目库 |

## 编译

1. 将仓库放在非 C 盘，在仓库同级的 `.DialBridge-local\Arduino15` 准备 ESP32-S3 开发板包、工具链和索引。本机验证使用 Arduino-ESP32 **3.3.11-cn**。已有安装可以从 Arduino15 复制对应的索引、`packages\builtin`、`packages\esp32\hardware` 和 S3 所需的 `packages\esp32\tools`。只在 IDE 内安装开发板包时，需确认这些文件已放入本地工作目录。
2. 在仓库根目录打开 PowerShell，执行下列命令。只编译时无需插入设备。

```powershell
.\build-arduino.cmd
if ($LASTEXITCODE -ne 0) { throw '编译失败' }
Get-Item "..\.DialBridge-local\build-ide\DialBridge.ino.bin"
```

也可运行 `.\build-arduino.ps1`，两者调用相同的编译流程。系统限制 PowerShell 脚本时直接用 CMD 入口。脚本优先使用 `..\.DialBridge-local\arduino-cli.exe` 和同目录的 `arduino-cli.yaml`。缺少这两个文件时分别从 Arduino IDE 安装目录和用户配置目录读取。脚本指定的开发板数据、用户库、缓存及临时目录均位于 `.DialBridge-local` 内。

编译参数已写入脚本。用 IDE 阅读代码时打开与目录同名的 `DialBridge.ino`。直接点击 IDE 编译可能选到全局 BLE 库，发布前请用项目脚本构建。

| 选项 | 值 |
| --- | --- |
| Board | ESP32S3 Dev Module |
| Flash Size | 32MB |
| Partition Scheme | 32M Flash (4.8MB APP/22MB FATFS)，标识符 `app5M_fat24M_32MB` |
| PSRAM | OPI PSRAM |
| USB Mode | Hardware CDC and JTAG |
| USB CDC On Boot | Enabled |

编译结果写到仓库外的 `..\.DialBridge-local\build-ide`。构建脚本把临时文件和 Arduino 编译缓存也放在这个仓库同级的本地工作目录中。仓库应放在非 C 盘。可以清理 build-ide、cache 和 temp，务必保留 signing 下的签名私钥。重新编译不会覆盖已归档的发布镜像，也不会自动烧录。

## USB 全量安装

> [!WARNING]
> 此操作会清空屏板的两个应用分区及用户数据。已能使用网页升级的屏板建议用 OTA。请先备份重要数据并核对端口，勿将此镜像写入 P4-3CAN。

本例在仓库根目录执行，使用开发板包内的 esptool 5。关闭串口监视器。将 `COM8` 替换为实际的 ESP32-S3 屏板端口，先核对设备型号和 32 MB 容量。

```powershell
$port = 'COM8'
$esp = (Resolve-Path '..\.DialBridge-local\Arduino15\packages\esp32\tools\esptool_py\5.3.1-cn\esptool.exe').Path
& $esp --chip esp32s3 --port $port flash-id
```

确认型号和容量后执行。全量镜像已经合并引导程序、分区表、OTA 初始数据和应用，不再分开写入。

```powershell
$dir = '.\releases\v87'
$file = 'DialBridge-v87.full.bin'
$bin = Join-Path $dir $file
$hash = (Get-FileHash -LiteralPath $bin -Algorithm SHA256 -ErrorAction Stop).Hash
if ((Get-Content "$dir\SHA256SUMS" -ErrorAction Stop) -notcontains "$hash  $file") { throw '文件校验失败' }
& $esp --chip esp32s3 --port $port --baud 460800 write-flash 0x0 $bin
if ($LASTEXITCODE -ne 0) { throw '烧录失败' }
```

等待写入和校验结束，重启后重新授权。上滑打开「设置」，在三种皮肤下方确认 **v87**。全量安装后热点密码恢复为初始值。

## 首次连接和日常操作

1. 确认 P4-3CAN 已刷入原作者固件（<https://github.com/baicyber/P4can-No-Reboot>），再给它通电并打开屏板蓝牙。屏板会扫描、连接并订阅通知。首次连接时按屏幕提示确认信任，可分别记住两块 P4-3CAN。未连接时显示遮罩，连接超时可重试。
2. 左右滑动切换极简仪表、主仪表、胎压页。上滑或短按 BOOT 打开设置，下滑或再次短按关闭。下拉或短按 PWR 打开车机控制，上滑或再次短按关闭。车机控制内部左右滑动切页。
3. 「设置」显示屏板自身电量，底部显示运行版本。主仪表顶部的续航和电量来自车辆，底部显示时间。D 挡停车时仍显示车尾和静止车道线。极简页在 P、N 挡显示大号挡位字母，在 D、R 挡显示速度及单位。
4. 主仪表电池图标与极简页电量弧共用阈值。超过 20% 为绿色，6% 至 20% 为橙黄色，5% 及以下为红色。0% 时弧长为零。无有效数据时显示 `-- km` 或 `--%`，不显示虚构电量。

车机控制页包含实际写操作。测试通信时只观察状态。副驾调节采用按住动作、松开停止，使用前确认车辆静止且座椅周围无人受阻。

### 连接屏板 WiFi 与校时

![手机网页通过 WiFi 接入屏板，屏板通过 BLE 连接 P4-3CAN，后者通过 CAN 连接车辆](docs/architecture-wifi.svg)

**热点名称为 `DialBridge-XXXX`**。屏板将 ESP32-S3 的出厂 MAC 按书写顺序转成十进制，取末四位，不足四位时前面补零，例如 `DialBridge-0001`。重启和改密不会改变名称。不同屏板仍可能重名，请以设置页显示的名称为准。

从 v83 或更早版本升级时，先连接旧热点 `S3-Dash`。升级重启后，选择设置页顶部显示的新名称，输入原热点密码，再回到原浏览器标签页核验升级结果。

手机或电脑可通过屏板热点查看诊断、导出日志、校时、更改热点密码和安装升级包。日常使用仪表不依赖此热点。

1. 在屏板上滑或短按 **BOOT**，进入「设置」并打开 **WiFi**。
2. 在手机的 WiFi 设置中连接设置页顶部显示的热点（如 **`DialBridge-0001`**），默认密码为 `12345678`。若手机提示网络无法访问互联网，请选择保持连接。
3. 在手机浏览器地址栏输入 **[http://192.168.8.1/](http://192.168.8.1/)**。屏板的本地 IP 是 **`192.168.8.1`**，使用 HTTP 访问。
4. 在网页底部选择「概览」或「诊断」查看状态。需要校时时，选择「校时」并点击「同步手机时间」，等待出现「校时成功，已回读确认」。
5. 用完后关闭屏板 WiFi，热点和网页服务会随之关闭。日常 BLE 取数无需保持热点开启。

### 查看和导出运行日志

**行车时无需打开热点。** 建议出发前先同步手机时间。未校时的事件只显示开机后经过的时长，事后校时不会修改历史记录。

1. 停车后连接屏板热点，打开 [http://192.168.8.1/#logs](http://192.168.8.1/#logs)，或在网页底部选择「日志」。
2. 等仪表恢复在线后点「刷新」，再点「导出 JSON」。浏览器会保存当前列表的快照。反馈问题时请附上文件、发生的大致时间和屏幕现象，例如出现连接雷达、语音重播或整机重新启动。
3. 导出后可关闭热点。普通重启保留记录，全量刷写会清空记录。

<img src="docs/ui/portal-logs.png" width="320" alt="运行日志示例，展示断联恢复和任务看门狗复位">

上图为模拟数据。列表按发生顺序倒排，最多保存 50 条。记录不包含热点密码、设备地址、车辆读数或原始报文。

- **蓝牙断联**。从屏板发现异常算起，到收到第一份有效车机快照为止。主动开关蓝牙不算故障。连续重试保留第一次现场，一分钟内再次断联可能被限频跳过。跨重启、手动中止、旧版记录或尚未恢复时，可能没有恢复耗时。
- **异常重启**。屏板启动时根据芯片报告的程序异常、看门狗、欠压等原因记录。复位前的内存、页面和通信状态每秒采样到保留内存，校验有效才显示。突然断电可能只识别为普通上电，无法保证留下现场。
- **记录范围**。旧版最多三条断联历史可继续读取。限频跳过次数和存储错误次数仅针对本次开机。空间不足时优先保留设置，日志可能不完整。网页「诊断」中的 P4-3CAN 重启原因与屏板自身的复位原因分开查看。

### 更改热点密码

1. 连接屏板显示的热点，打开 [http://192.168.8.1/#update](http://192.168.8.1/#update)，也可在网页底部点「升级」。
2. 展开「更改 Wi-Fi 密码」，输入当前密码。首次使用为 `12345678`，改过后请用上次保存的密码。
3. 在「新密码」和「确认新密码」中输入相同内容。新密码须和当前密码不同，限 8 至 63 位可打印 ASCII 字符，首尾不能有空格。
4. 点击「保存新密码」。看到「已回读确认」后，在屏板「设置」里关闭再打开 Wi-Fi。**重开热点后新密码才会生效**。
5. 手机或电脑使用新密码重新连接。若系统仍自动使用旧密码，先忽略该网络再加入。改密不会修改 P4-3CAN 的热点。

网页使用本地 HTTP，不另设网页登录密码。请先修改默认密码，避免他人在附近连接，用完关闭热点。无人连接约五分钟后，热点会自动关闭。

### 手机或电脑在线 OTA 升级

| 升级页 · 选择本地签名包 | 同一页下方 · 修改热点密码 |
| :---: | :---: |
| ![核对版本并上传](docs/ui/portal-3.png) | ![更改热点密码](docs/ui/portal-4.png) |

1. **先下载，再连热点。** 将 [v87 签名包](releases/v87/DialBridge-v87.ota.bin) 保存到手机「文件」或电脑本地。OTA 由浏览器上传本地文件，屏板无需联网下载。没有「升级」页的旧版请先通过 USB 全量安装。
2. 停车后操作，接入外部电源或确认**屏板自身电量至少 30%**。打开屏板 Wi-Fi，保持「设置」页打开并松开手指。手机或电脑连接屏板显示的热点，用浏览器打开 **[http://192.168.8.1/#update](http://192.168.8.1/#update)**。
3. 点「选择签名固件」，只选 `.ota.bin`。核对当前版本和目标版本，允许同版本重装或升级，禁止网页降级。不要选择 `.full.bin`、编译目录下的裸应用或 P4-3CAN 固件。
4. 点击「校验并升级」并确认。不要断电、关闭设置、切换网络或离开浏览器。屏板校验签名和机型，分块写入备用分区，再校验应用并从 Flash 回读 SHA-256。全部通过后才切换启动分区。
5. 屏板会自动重启，热点临时重开约三分钟。重新连接屏板显示的新热点 并回到原浏览器标签页，等待「升级成功，已核对运行版本与镜像摘要」。也可在屏板「设置」底部和网页「当前运行版本」核对版本。下次正常开机仍默认关闭热点。

如果页面没有恢复，先检查手机是否自动切到了其他 Wi-Fi，再重新访问上述地址。文件不匹配时请确认已下载原始签名包；上传中断时先查看当前版本再决定是否重试。不要以网页进度达到 100% 作为升级成功的依据。

## 生成并归档发布固件

在已配置上述 Arduino 环境的 Windows 构建机上，使用含 `cryptography` 的 Python 3.10 或更新版本。签名私钥位于仓库同级的 `..\.DialBridge-local\signing\ota-p256.pem`，必须与屏板内置公钥匹配。私钥须离线备份，禁止提交到仓库。没有匹配私钥时仍能编译 USB 镜像，但无法发布现有屏板信任的 OTA 包。

1. 发布新版前，只修改 [FirmwareVersion.h](firmware/DialBridge/FirmwareVersion.h) 中的 `DIAL_VERSION`。设置页、串口、网页和打包工具共用它。
2. 在仓库根目录执行下面的命令。脚本从同一次编译生成两个包，不连接设备，不上传 GitHub。

```powershell
.\build-release.cmd
if ($LASTEXITCODE -ne 0) { throw '构建或打包失败' }
```

3. 检查 `releases/v<版本号>/`。以 v87 为例：

```text
releases/v87/
├── DialBridge-v87.full.bin    USB 从 0x0 写入，32 MiB
├── DialBridge-v87.ota.bin     网页使用，含 160 字节签名头
└── SHA256SUMS                 两个文件的 SHA-256
```

4. 每版发布时同时附上以上三个文件。脚本核对四段镜像偏移、签名、版本和应用内容，写入后再次比对。任一检查失败不会发布半套文件。已有同版目录不会覆盖，重新发布请递增版本号。

仅编译时用 `build-arduino.cmd`，其 `DialBridge.ino.merged.bin` 是 USB 全量镜像。只需签名时可在编译后执行 `python -B tools/sign-ota.py`，输出位于 `..\.DialBridge-local\`。正式发布统一使用双包脚本。

### 台架静音与诊断

USB 串口使用 115200 波特。发送单个大写 `M` 临时关闭功放，发送小写 `m` 或重启恢复原音量。静音期间音频任务照常运行。发送大写 `L` 可直接导出与网页相同的 JSON。用 `?` 读取状态和最近三条异常，`muted=1` 表示已静音，`powerOns` 是开机以来功放开启次数，压测期间应保持不变。播报结束后 `busy`、`channels`、`amp` 应回到 0。为兼容既有采样工具，串口版本行仍保留 `CircularDemo` 前缀。

## 工作原理

- **通信**。[P4-3CAN 通信模块](firmware/DialBridge/P4Link.h) 通过 BLE 发送带编号的 API 请求。通知回调把分片放进有界队列，工作任务检查响应编号、声明长度和结束行。页面显示的路径名对应 P4-3CAN 的接口，日常取数无需手机连接 P4-3CAN 热点。
- **失效处理**。车速必须同时满足有效和新鲜标志。[`VehicleSignals.h`](firmware/DialBridge/VehicleSignals.h) 处理倒车速度的符号和回绕。缺失值与真实零值分开处理。[`TripStats.h`](firmware/DialBridge/TripStats.h) 根据相邻有效速度和时间积分，间隔超过 5 秒或断线时跳过缺口。
- **渲染**。[`Cluster.h`](firmware/DialBridge/Cluster.h) 和 [`MinimalDial.h`](firmware/DialBridge/MinimalDial.h) 负责仪表。具备双帧缓存时复用活动屏，由 [`SlideFrame.h`](firmware/DialBridge/SlideFrame.h) 按行合成切换动画，减少反复创建整页对象导致的内存碎片。
- **语音**。[`VoicePrompt.h`](firmware/DialBridge/VoicePrompt.h) 按连接状态触发提示音。音频数据保存在 Flash，播放结束后关闭功放并释放播放资源。音量由设置调节。

| 显示项 | 数据来源及限制 |
| --- | --- |
| 车速、方向盘扭矩 | `/api/nag/stats`。扭矩可以带符号，代表转向扭矩 |
| 挡位、辅助驾驶状态、CAN 活动 | `/api/snapshot` 等。P4-3CAN 在线不代表各路 CAN 正在接收有效车辆数据 |
| 电池包温度、车外温度 | `/api/preheat/stats`。取决于来源和更新时间 |
| 四轮胎压 | [当前读数不可靠](#已知问题)。`/api/fflab` 的 `fl/fr/rl/rr` 分别对应左前、右前、左后、右后。毫巴除以 1000 得到 bar，缺失时独立显示占位符 |
| 电机功率 | 胎压页显示前、后电机的功率，单位为 kW。缺失时显示 `-- kW` |
| 盲区提示 | 按作者 [App 页面包](https://github.com/baicyber/P4can-No-Reboot/releases/latest/download/p4-ui-update.json) v32 的映射读取 `/api/fflab` 的 `left/right`。1 表示有目标，2 表示警示，均在主仪表和极简仪表对应侧显示渐隐红光。0、空值和未知值不触发。采样超过 1.2 秒即熄灭，实际延迟受蓝牙轮询影响。未亮起不能说明侧方安全，请以原车提示和实际观察为准。 |
| 本次行驶距离、平均与峰值速度（仅内部统计） | 屏板本地计算。不能用作车辆总里程或剩余续航 |
| 车辆电量、剩余续航 | v66 起通过 BLE 读取 `/api/fflab`。v87 起优先使用 `socBms ÷ 10`，原始值缺失或超出 0～1000 时改用 `soc`（0～100）。两者均无效时显示 `--%`。预计续航取 `km`。已实车验证车辆电量显示正常，剩余续航仍待实车核对 |
| P4-3CAN 运行诊断 | `/api/system/stats`、`/api/system/chip-temp`。芯片温度仅表示 P4-3CAN 自身温度 |

## 维护依赖和素材

项目携带 LVGL 8.4.0、`lv_conf.h`、Arduino GFX 1.6.4、SensorLib 0.3.3、XPowersLib 0.2.6 及基于 Arduino-ESP32 3.3.11 的[项目蓝牙库](libraries/P4BLE/)。显示、触摸和电源库按 CO5300、ESP32 QSPI、CST 和 AXP2101 裁剪。该蓝牙库包含连接超时和通知分段处理改动。保留各库的许可和版权信息。SPI、Wire、Preferences、Network、WiFi 随 ESP32 开发板包提供。

普通编译直接使用已生成的资源。只有修改素材时才需要 Python 3，图像转换还需要 Pillow 和 Windows 字体，音频转换需要 FFmpeg。以下命令分别更新网页、语音和胎压页素材，执行后重新编译。

```powershell
python tools/assets/portal-build.py
python tools/assets/build-voice.py
.\tools\assets\tire-art.ps1
```

硬件资料见 [微雪文档](https://docs.waveshare.net/ESP32-S3-Touch-AMOLED-1.75C/Resources-And-Documents/) 和 [官方示例](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75C)。

## 已知问题

1. **关机断电后需要重新校时。** 当前圆屏板没有可在断电后独立计时的实时时钟（RTC）。重新开机后，请用手机连接屏板的 Wi-Fi 热点，打开 [http://192.168.8.1/](http://192.168.8.1/)，在「校时」页点击「同步手机时间」。看到「校时成功，已回读确认」后即可关闭热点。

2. **四轮胎压暂时无法正确读取。** 胎压数据由 P4-3CAN 提供。目前实车测试所用的上游固件尚未正确解析四轮胎压，需等待上游固件更新后再验证。页面截图中的数值仅用于演示布局，请以车辆原厂显示的胎压为准。

---

<p align="center">
  <strong>支持作者</strong>
</p>

<p align="center">
  开源不易。如果小圆表对你有所帮助，欢迎扫码赞赏，支持我继续改进它。
</p>

<p align="center">
  <img src="docs/support.png" alt="微信赞赏码，扫码支持小圆表作者" width="260">
</p>
