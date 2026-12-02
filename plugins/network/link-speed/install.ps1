param(
    [string]$TrafficMonitorDir = '',
    [string]$Dll = '',
    [switch]$NoRestart,
    [string]$EnableItems = 'link_speed_aggregate'
)

$ErrorActionPreference = 'Stop'
try { [Console]::OutputEncoding = [System.Text.Encoding]::UTF8 } catch { }

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
if ([string]::IsNullOrWhiteSpace($Dll)) { $Dll = Join-Path $root 'bin\LinkSpeedPlugin.dll' }

function Write-Step([string]$text) { Write-Host "== $text ==" -ForegroundColor Cyan }
function Write-Ok([string]$text) { Write-Host "  $text" -ForegroundColor Green }
function Write-Warn([string]$text) { Write-Host "  $text" -ForegroundColor Yellow }

# ---------- 1. 定位 TrafficMonitor ----------
if ([string]::IsNullOrWhiteSpace($TrafficMonitorDir)) {
    $proc = Get-Process -Name 'TrafficMonitor' -ErrorAction SilentlyContinue |
            Where-Object { $_.Path } | Select-Object -First 1
    if ($proc) {
        $TrafficMonitorDir = Split-Path -Parent $proc.Path
    } else {
        $candidates = @(
            'D:\TrafficMonitor_V1.86_x64\TrafficMonitor_V1.86_x64',
            'C:\TrafficMonitor',
            (Join-Path $env:ProgramFiles 'TrafficMonitor'),
            (Join-Path ${env:ProgramFiles(x86)} 'TrafficMonitor')
        )
        foreach ($c in $candidates) {
            if (Test-Path (Join-Path $c 'TrafficMonitor.exe')) { $TrafficMonitorDir = $c; break }
        }
    }
}
if ([string]::IsNullOrWhiteSpace($TrafficMonitorDir) -or
    -not (Test-Path (Join-Path $TrafficMonitorDir 'TrafficMonitor.exe'))) {
    throw "找不到 TrafficMonitor.exe，请用 -TrafficMonitorDir 指定安装目录"
}
if (-not (Test-Path $Dll)) { throw "找不到插件 DLL：$Dll（请先运行 build.ps1）" }

$exe = Join-Path $TrafficMonitorDir 'TrafficMonitor.exe'
$ini = Join-Path $TrafficMonitorDir 'config.ini'
$pluginDir = Join-Path $TrafficMonitorDir 'plugins'
Write-Step "安装到 $TrafficMonitorDir"

# ---------- 2. 关闭 TrafficMonitor ----------
$running = Get-Process -Name 'TrafficMonitor' -ErrorAction SilentlyContinue
if ($running) {
    Write-Step '关闭 TrafficMonitor'
    & taskkill.exe /IM TrafficMonitor.exe | Out-Null
    for ($i = 0; $i -lt 20; $i++) {
        Start-Sleep -Milliseconds 300
        if (-not (Get-Process -Name 'TrafficMonitor' -ErrorAction SilentlyContinue)) { break }
    }
    if (Get-Process -Name 'TrafficMonitor' -ErrorAction SilentlyContinue) {
        Write-Warn '正常退出超时，强制结束'
        & taskkill.exe /F /IM TrafficMonitor.exe | Out-Null
        Start-Sleep -Milliseconds 500
    }
    Write-Ok '已关闭'
} else {
    Write-Ok 'TrafficMonitor 未在运行'
}

# ---------- 3. 备份配置 ----------
if (Test-Path $ini) {
    $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $backup = "$ini.bak-$stamp"
    Copy-Item -LiteralPath $ini -Destination $backup -Force
    Write-Ok "已备份配置：$backup"
}

# ---------- 4. 放入插件 ----------
New-Item -ItemType Directory -Force -Path $pluginDir | Out-Null
Copy-Item -LiteralPath $Dll -Destination (Join-Path $pluginDir 'LinkSpeedPlugin.dll') -Force
Write-Ok "已放入插件：plugins\LinkSpeedPlugin.dll"

# ---------- 5. 写入任务栏显示项 ----------
# config.ini 可能是 ANSI/UTF-8/UTF-16，这里用 Latin-1 做字节级替换，
# 只改动 plugin_display_item 这一行（内容为 ASCII），不影响其它字节。
if (Test-Path $ini) {
    $bytes = [System.IO.File]::ReadAllBytes($ini)
    $latin1 = [System.Text.Encoding]::GetEncoding(28591)
    $text = $latin1.GetString($bytes)
    $pattern = '(?m)^plugin_display_item[ \t]*=[^\r\n]*'
    if ($text -match $pattern) {
        $replacement = 'plugin_display_item = ' + $EnableItems
        $newText = [regex]::Replace($text, $pattern, [System.Text.RegularExpressions.MatchEvaluator] {
            param($m) $replacement
        })
        [System.IO.File]::WriteAllBytes($ini, $latin1.GetBytes($newText))
        Write-Ok "已设置 plugin_display_item = $EnableItems"
    } else {
        Write-Warn 'config.ini 中未找到 plugin_display_item 行，跳过（请手动在任务栏窗口设置中勾选插件项目）'
    }
} else {
    Write-Warn '未找到 config.ini（可能不是便携模式），请在 TrafficMonitor 中手动勾选插件项目'
}

# ---------- 6. 启动 ----------
if (-not $NoRestart) {
    Write-Step '启动 TrafficMonitor'
    Start-Process -FilePath $exe -WorkingDirectory $TrafficMonitorDir | Out-Null
    Start-Sleep -Seconds 3
    $proc = Get-Process -Name 'TrafficMonitor' -ErrorAction SilentlyContinue
    if ($proc) {
        Write-Ok ("已启动，PID {0}" -f ($proc | Select-Object -First 1).Id)
    } else {
        Write-Warn '启动后未检测到进程，请手动打开 TrafficMonitor'
    }
}

Write-Step '完成'
Write-Host '  任务栏窗口现在应显示「链路: 1 Gbps」这样的项目。' -ForegroundColor Gray
Write-Host '  若未显示：在任务栏窗口上右键 → 显示设置 → 勾选“聚合链路速率”。' -ForegroundColor Gray
