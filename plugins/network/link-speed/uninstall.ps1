param(
    [string]$TrafficMonitorDir = ''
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

function Write-Step([string]$text) { Write-Host "== $text ==" -ForegroundColor Cyan }
function Write-Ok([string]$text) { Write-Host "  $text" -ForegroundColor Green }
function Write-Warn([string]$text) { Write-Host "  $text" -ForegroundColor Yellow }

$exe = Join-Path $TrafficMonitorDir 'TrafficMonitor.exe'
$ini = Join-Path $TrafficMonitorDir 'config.ini'
$pluginDir = Join-Path $TrafficMonitorDir 'plugins'
if (-not (Test-Path $exe)) { throw "找不到 TrafficMonitor.exe：$exe" }

Write-Step '关闭 TrafficMonitor'
$running = Get-Process -Name 'TrafficMonitor' -ErrorAction SilentlyContinue
if ($running) {
    & taskkill.exe /IM TrafficMonitor.exe 2>$null | Out-Null
    Start-Sleep -Seconds 2
    if (Get-Process -Name 'TrafficMonitor' -ErrorAction SilentlyContinue) {
        & taskkill.exe /F /IM TrafficMonitor.exe 2>$null | Out-Null
        Start-Sleep -Milliseconds 800
    }
    Write-Ok '已关闭'
} else {
    Write-Ok 'TrafficMonitor 未在运行'
}

Write-Step '移除插件文件'
$removed = 0
foreach ($name in @('LinkSpeedPlugin.dll', 'LinkSpeedPlugin.ini', 'LinkSpeedPlugin.log')) {
    $file = Join-Path $pluginDir $name
    if (Test-Path $file) { Remove-Item -LiteralPath $file -Force; Write-Ok "已删除 $name"; $removed++ }
}
if ($removed -eq 0) { Write-Ok '插件文件本来就不存在' }

Write-Step '清空任务栏显示项'
if (Test-Path $ini) {
    $bytes = [System.IO.File]::ReadAllBytes($ini)
    $latin1 = [System.Text.Encoding]::GetEncoding(28591)
    $text = $latin1.GetString($bytes)
    $pattern = '(?m)^plugin_display_item[ \t]*=[^\r\n]*'
    if ($text -match $pattern) {
        $text = [regex]::Replace($text, $pattern, 'plugin_display_item = ')
        [System.IO.File]::WriteAllBytes($ini, $latin1.GetBytes($text))
        Write-Ok 'plugin_display_item 已清空'
    } else {
        Write-Warn '配置中没有 plugin_display_item 行，跳过'
    }
}

Write-Step '重新启动 TrafficMonitor'
Start-Process -FilePath $exe -WorkingDirectory $TrafficMonitorDir | Out-Null
Start-Sleep -Seconds 2
if (Get-Process -Name 'TrafficMonitor' -ErrorAction SilentlyContinue) {
    Write-Ok '已启动'
} else {
    Write-Warn '未检测到进程，请手动启动'
}
Write-Step '卸载完成'
