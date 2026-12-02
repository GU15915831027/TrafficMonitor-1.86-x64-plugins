# apply-interval.ps1
# 修改聚合链路速率的采样间隔（默认 1 分钟），需要时同时替换 bin 里新编译的 DLL。
#
# 用法（管理员 PowerShell，因为替换 DLL 要先结束 TrafficMonitor）：
#   powershell -ExecutionPolicy Bypass -File .\apply-interval.ps1
#   powershell -ExecutionPolicy Bypass -File .\apply-interval.ps1 -Minutes 5 -KeepDll
#
# 说明：
#   * 只改间隔的话其实不用这个脚本——插件会监视 LinkSpeedPlugin.ini 的修改时间，
#     直接改 interval_minutes 就会在 1 秒内自动重载，不用重启 TrafficMonitor。
#   * 这个脚本是给「要换 DLL」或「TM 正被其它会话占用」时用的。
#   * -KeepDll 表示不替换 DLL，只写配置并重启。

param(
    [int]$Minutes = 1,
    [string]$TrafficMonitorDir = '',
    [switch]$KeepDll
)

if ([string]::IsNullOrWhiteSpace($TrafficMonitorDir)) {
    $proc = Get-Process -Name 'TrafficMonitor' -ErrorAction SilentlyContinue |
            Where-Object { $_.Path } | Select-Object -First 1
    if ($proc) { $TrafficMonitorDir = Split-Path -Parent $proc.Path }
}
if ([string]::IsNullOrWhiteSpace($TrafficMonitorDir)) {
    throw '请用 -TrafficMonitorDir 指定 TrafficMonitor.exe 所在目录'
}
$ErrorActionPreference = 'Stop'
try { [Console]::OutputEncoding = [System.Text.Encoding]::UTF8 } catch { }

if ($Minutes -lt 1 -or $Minutes -gt 1440) { throw 'Minutes 必须在 1~1440 之间' }

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$src = Join-Path $root 'bin\LinkSpeedPlugin.dll'
$exe = Join-Path $TrafficMonitorDir 'TrafficMonitor.exe'
$pluginDir = Join-Path $TrafficMonitorDir 'plugins'
$dll = Join-Path $pluginDir 'LinkSpeedPlugin.dll'
$ini = Join-Path $pluginDir 'LinkSpeedPlugin.ini'

if (-not (Test-Path $exe)) { throw "找不到 $exe" }
if (-not $KeepDll -and -not (Test-Path $src)) { throw "找不到 $src，请先运行 build.ps1" }

# ---- 关闭 TrafficMonitor ----
$running = Get-Process -Name TrafficMonitor -ErrorAction SilentlyContinue
if ($running) {
    Write-Host '== 关闭 TrafficMonitor ==' -ForegroundColor Cyan
    & taskkill.exe /IM TrafficMonitor.exe 2>$null | Out-Null
    for ($i = 0; $i -lt 30; $i++) {
        Start-Sleep -Milliseconds 300
        if (-not (Get-Process -Name TrafficMonitor -ErrorAction SilentlyContinue)) { break }
    }
    if (Get-Process -Name TrafficMonitor -ErrorAction SilentlyContinue) {
        & taskkill.exe /F /IM TrafficMonitor.exe 2>$null | Out-Null
        Start-Sleep -Milliseconds 800
    }
}
if (Get-Process -Name TrafficMonitor -ErrorAction SilentlyContinue) {
    throw 'TrafficMonitor 仍在运行，请用管理员权限重试'
}
Write-Host '  已关闭' -ForegroundColor Green

# ---- 写间隔 ----
New-Item -ItemType Directory -Force -Path $pluginDir | Out-Null
if (Test-Path $ini) {
    Copy-Item -LiteralPath $ini -Destination "$ini.bak-$(Get-Date -Format yyyyMMdd-HHmmss)" -Force
    $text = Get-Content -LiteralPath $ini -Raw
    if ($text -match '(?m)^\s*interval_minutes\s*=') {
        $text = [regex]::Replace($text, '(?m)^\s*interval_minutes\s*=.*$', "interval_minutes=$Minutes")
    } else {
        $text = $text.TrimEnd() + "`r`ninterval_minutes=$Minutes`r`n"
    }
} else {
    $text = "[settings]`r`ninterval_minutes=$Minutes`r`ninclude_virtual=0`r`nlog_samples=1`r`n"
}
Set-Content -LiteralPath $ini -Value $text.TrimEnd() -Encoding ASCII
Write-Host "  已设置 interval_minutes=$Minutes" -ForegroundColor Green

# ---- 替换 DLL ----
if (-not $KeepDll) {
    Copy-Item -LiteralPath $src -Destination $dll -Force
    Write-Host "  已替换 $dll" -ForegroundColor Green
} else {
    Write-Host '  跳过 DLL 替换（-KeepDll）' -ForegroundColor Yellow
}

# ---- 重新启动 ----
Start-Process -FilePath $exe -WorkingDirectory $TrafficMonitorDir | Out-Null
Start-Sleep -Seconds 3
$p = Get-Process -Name TrafficMonitor -ErrorAction SilentlyContinue
if ($p) {
    Write-Host ("== 已启动，PID {0} ==" -f ($p | Select-Object -First 1).Id) -ForegroundColor Green
} else {
    Write-Host '启动后未检测到进程，请手动打开 TrafficMonitor' -ForegroundColor Yellow
}

Write-Host "完成：采样间隔 $Minutes 分钟。" -ForegroundColor Gray
