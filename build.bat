@echo off
setlocal
REM Build both plugins with MinGW-w64 (x64). Requires g++ in PATH.
set OUT=dist
if not exist %OUT% mkdir %OUT%

g++ -shared -O2 -static -static-libgcc -static-libstdc++ -Iinclude -o %OUT%\PeripheralBattery.dll src\PeripheralBattery.cpp -lsetupapi -lhid
if errorlevel 1 goto fail

g++ -shared -O2 -static -static-libgcc -static-libstdc++ -Iinclude -o %OUT%\XmrthTraffic.dll src\XmrthTraffic.cpp -lwinhttp
if errorlevel 1 goto fail

echo Built:
dir /b %OUT%
exit /b 0

:fail
echo Build failed.
exit /b 1
