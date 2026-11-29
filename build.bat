@echo off
setlocal
REM Build the plugin with MinGW-w64 (x64). Requires g++ in PATH.
set OUT=dist
if not exist %OUT% mkdir %OUT%
g++ -shared -O2 -static -static-libgcc -static-libstdc++ -Iinclude -o %OUT%\PeripheralBattery.dll src\PeripheralBattery.cpp -lsetupapi -lhid
if errorlevel 1 (
    echo Build failed.
    exit /b 1
)
echo Built %OUT%\PeripheralBattery.dll
