@echo off
setlocal
rem 按脚本所在目录计算工作路径，避免从其他目录运行时误用系统盘。
for %%D in ("%~dp0..\.DialBridge-local") do set "work=%%~fD"
if /i "%work:~0,2%"=="C:" (
  echo DialBridge requires a non-C drive for its workspace.
  exit /b 3
)
rem 编译输出和缓存都放在仓库外，避免大文件进入版本库。
set "output=%work%\build-ide"
rem 为编译器及其子进程指定同一个临时目录。
set "TEMP=%work%\temp"
set "TMP=%TEMP%"
set "TMPDIR=%TEMP%"
rem 单独保留可复用的编译缓存，重新打包时不必复制到发布目录。
set "ARDUINO_BUILD_CACHE_PATH=%work%\cache"
rem 把开发板依赖的下载文件与正式固件分开保存。
set "ARDUINO_DIRECTORIES_DOWNLOADS=%work%\downloads"
set "PYTHONDONTWRITEBYTECODE=1"
for %%D in ("%output%" "%TEMP%" "%ARDUINO_BUILD_CACHE_PATH%" "%ARDUINO_DIRECTORIES_DOWNLOADS%") do (
  if not exist "%%~D\" mkdir "%%~D"
  if not exist "%%~D\" exit /b 4
)
rem 优先使用本地工具链，不存在时从已安装的开发环境查找。
set "cli=%ProgramFiles%\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
rem 本地配置文件可以覆盖开发环境的默认配置。
set "config=%USERPROFILE%\.arduinoIDE\arduino-cli.yaml"
if exist "%work%\arduino-cli.exe" set "cli=%work%\arduino-cli.exe"
if exist "%work%\arduino-cli.yaml" set "config=%work%\arduino-cli.yaml"
set "ARDUINO_DIRECTORIES_DATA=%work%\Arduino15"
set "ARDUINO_DIRECTORIES_USER=%work%\sketchbook"
set "LOCALAPPDATA=%work%"
set "APPDATA=%work%"
rem 分区方案与全量镜像偏移、应用分区大小配套，改动前需同步核对。
set "board=esp32:esp32:esp32s3:FlashSize=32M,PartitionScheme=app5M_fat24M_32MB,PSRAM=opi,USBMode=hwcdc,CDCOnBoot=cdc"
rem 显式指定随仓库提供的库，避免系统中同名版本覆盖蓝牙修复。
"%cli%" compile --jobs 2 --config-file "%config%" --library "%~dp0libraries\P4BLE" --library "%~dp0libraries\lvgl" --library "%~dp0libraries\GFX_Library_for_Arduino" --library "%~dp0libraries\SensorLib" --library "%~dp0libraries\XPowersLib" --fqbn "%board%" --build-path "%output%" "%~dp0firmware\DialBridge"
if errorlevel 1 exit /b 1
if not exist "%output%\DialBridge.ino.bin" exit /b 2
echo Firmware: "%output%\DialBridge.ino.bin"
exit /b 0
