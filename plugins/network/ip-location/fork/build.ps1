param(
    [string]$Toolchain = '..\..\TrafficMonitor-LinkSpeed\.toolchain\kit\w64devkit',
    [switch]$SkipTest
)

$ErrorActionPreference = 'Stop'
try { [Console]::OutputEncoding = [System.Text.Encoding]::UTF8 } catch { }

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$srcDir = Join-Path $root 'src'
$binDir = Join-Path $root 'bin'
New-Item -ItemType Directory -Force -Path $binDir | Out-Null

$gpp = Join-Path $root (Join-Path $Toolchain 'bin\g++.exe')
if (-not (Test-Path $gpp)) {
    $cmd = Get-Command g++.exe -ErrorAction SilentlyContinue
    if ($cmd) { $gpp = $cmd.Source } else { throw "找不到 g++.exe，请用 -Toolchain 指定 w64devkit 目录（当前: $gpp）" }
}

# 编译器临时目录：%TEMP% 无写权限时退回工作区
$tmpDir = Join-Path $root '.tmp'
New-Item -ItemType Directory -Force -Path $tmpDir | Out-Null
$env:TMP = $tmpDir
$env:TEMP = $tmpDir

$dll = Join-Path $binDir 'IPLocationPlugin.dll'
$common = @(
    '-std=c++17', '-O2',
    '-Wno-unused-parameter', '-Wno-unknown-pragmas', '-Wno-cast-function-type',
    '-DUNICODE', '-D_UNICODE', '-DWIN32_LEAN_AND_MEAN', '-DNOMINMAX',
    '-static', '-static-libgcc', '-static-libstdc++',
    '-Wl,--no-insert-timestamp'
)

Write-Host '== 编译 IPLocationPlugin（含刷新命令） ==' -ForegroundColor Cyan
$sources = @(
    (Join-Path $srcDir 'IPLocationPlugin.cpp'),
    (Join-Path $srcDir 'IPLocationItem.cpp'),
    (Join-Path $srcDir 'NetworkHelper.cpp')
)
& $gpp @common -pthread -shared -s -o $dll @sources -lwinhttp -lole32 -luuid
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
if ($machine -ne 0x8664) { throw '生成的不是 x64 DLL' }

if (-not $SkipTest) {
    Write-Host '== 编译自检宿主 ==' -ForegroundColor Cyan
    $testExe = Join-Path $binDir 'ip_host_test.exe'
    & $gpp @common -municode -o $testExe (Join-Path $srcDir 'host_test.cpp')
    if ($LASTEXITCODE -ne 0) { throw '自检宿主编译失败' }
    & $testExe $dll
    if ($LASTEXITCODE -ne 0) { throw "自检失败，退出码 $LASTEXITCODE" }
    Write-Host '== 自检通过 ==' -ForegroundColor Green
}
