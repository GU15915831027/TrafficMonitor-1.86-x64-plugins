param(
    [string]$Toolchain = "$env:TEMP\tm_sdk\w64devkit\w64devkit",
    [switch]$SkipTest
)

$ErrorActionPreference = 'Stop'
try { [Console]::OutputEncoding = [System.Text.Encoding]::UTF8 } catch { }

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$srcDir = Join-Path $root 'src'
$binDir = Join-Path $root 'bin'
New-Item -ItemType Directory -Force -Path $binDir | Out-Null

$gpp = Join-Path $Toolchain 'bin\g++.exe'
if (-not (Test-Path $gpp)) {
    $cmd = Get-Command g++.exe -ErrorAction SilentlyContinue
    if ($cmd) { $gpp = $cmd.Source } else { throw "找不到 g++.exe，请用 -Toolchain 指定 w64devkit 目录" }
}

$dll = Join-Path $binDir 'LinkSpeedPlugin.dll'
$common = @(
    '-std=c++17', '-O2',
    '-Wno-unused-parameter', '-Wno-unknown-pragmas', '-Wno-cast-function-type',
    '-DUNICODE', '-D_UNICODE',
    '-static', '-static-libgcc', '-static-libstdc++',
    '-Wl,--no-insert-timestamp'
)

Write-Host "== 编译插件 DLL ==" -ForegroundColor Cyan
& $gpp @common -shared -s -o $dll (Join-Path $srcDir 'LinkSpeedPlugin.cpp') -liphlpapi -lws2_32
if ($LASTEXITCODE -ne 0) { throw "编译失败，退出码 $LASTEXITCODE" }

# 校验 PE 头：必须是 x64 (0x8664)
$fs = [System.IO.File]::OpenRead($dll)
try {
    $br = New-Object System.IO.BinaryReader($fs)
    $fs.Position = 0x3C
    $peOffset = $br.ReadInt32()
    $fs.Position = $peOffset + 4
    $machine = $br.ReadUInt16()
} finally { $fs.Dispose() }
$arch = if ($machine -eq 0x8664) { 'x64' } elseif ($machine -eq 0x14c) { 'x86' } else { "unknown(0x{0:X4})" -f $machine }
Write-Host ("生成: {0}  ({1:N0} 字节, {2})" -f $dll, (Get-Item $dll).Length, $arch) -ForegroundColor Green
if ($machine -ne 0x8664) { throw "生成的不是 x64 DLL，TrafficMonitor x64 无法加载" }

if (-not $SkipTest) {
    Write-Host "== 编译测试宿主并验证接口 ==" -ForegroundColor Cyan
    $testExe = Join-Path $binDir 'host_test.exe'
    & $gpp @common -municode -o $testExe (Join-Path $srcDir 'host_test.cpp') -lws2_32 -liphlpapi
    if ($LASTEXITCODE -ne 0) { throw "测试宿主编译失败" }
    & $testExe $dll
    if ($LASTEXITCODE -ne 0) { throw "接口自检失败，退出码 $LASTEXITCODE" }
    Write-Host "== 自检通过 ==" -ForegroundColor Green
}
