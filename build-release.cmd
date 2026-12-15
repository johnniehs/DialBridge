@echo off
setlocal
rem 切换到项目根目录，使相对路径不依赖调用位置。
cd /d "%~dp0" || exit /b 1
if /i "%~d0"=="C:" exit /b 3
set "TEMP=%~dp0..\.DialBridge-local\temp"
set "TMP=%TEMP%"
set "PYTHONDONTWRITEBYTECODE=1"
rem 先编译再打包，编译失败时不能继续发布旧镜像。
call build-arduino.cmd
if errorlevel 1 exit /b 1
rem 打包脚本还会检查镜像布局、升级签名和写回文件。
python -B tools\package-release.py
exit /b %errorlevel%
