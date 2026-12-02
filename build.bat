@echo off
setlocal
REM 用 MinGW-w64 (x64) 构建「外设电量」和「VPN 剩余流量」两个插件，需要 g++ 在 PATH 里。
REM 聚合链路速率 / 公网 IP 两个插件用各自的 PowerShell 脚本构建（见 README）。
set OUT=dist
if not exist %OUT% mkdir %OUT%

g++ -shared -O2 -static -static-libgcc -static-libstdc++ -Iinclude -o %OUT%\PeripheralBattery.dll plugins\devices\peripheral-battery\src\PeripheralBattery.cpp -lsetupapi -lhid
if errorlevel 1 goto fail

g++ -shared -O2 -static -static-libgcc -static-libstdc++ -Iinclude -o %OUT%\XmrthTraffic.dll plugins\network\vpn-traffic\src\XmrthTraffic.cpp -lwinhttp
if errorlevel 1 goto fail

echo Built:
dir /b %OUT%
exit /b 0

:fail
echo Build failed.
exit /b 1
