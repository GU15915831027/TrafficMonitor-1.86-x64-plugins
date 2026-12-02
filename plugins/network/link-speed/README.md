# 聚合链路速率 —— TrafficMonitor 1.86 (x64) 插件

把「本机所有已连接网卡的协商链路速率之和」作为一个显示项目，直接画在
TrafficMonitor 的任务栏窗口里。默认每 **1 分钟**重新采样一次（可配置）。

![任务栏效果](docs/taskbar_zoom.png)

## 实测情况

- 在 TrafficMonitor V1.86 x64 上跑通：任务栏显示 `链路: 1 Gbps`（单张千兆网卡环境）
- `config.ini` 的 `[task_bar] plugin_display_item` 加上 `link_speed_aggregate` 即可启用
- 采样间隔可改（示例用 1 分钟），改完即时生效、无需重启

## 工作原理

插件随 TrafficMonitor 加载（导出 `TMPluginGetInstance`，接口 API 版本 7，对应 1.86）。
TrafficMonitor 每秒调用一次 `DataRequired()`，插件内部只在距上次采样超过 N 分钟时
才真正枚举网卡，其余时间直接返回缓存文本，开销可以忽略。

采样用 `GetAdaptersAddresses()`（不是 WMI），取每张网卡的
`TransmitLinkSpeed / ReceiveLinkSpeed`，把满足下面条件的网卡速率相加：

- 状态为 `Up`（已连接）
- 不是回环 / 隧道网卡
- 名称或描述里不含虚拟网卡关键字（Hyper-V、VMware、TAP、VPN、Tailscale、Clash…）
- 速率大于 0

展示格式：`1 Gbps`、`2.5 Gbps`、`100 Mbps`、`10 Kbps`。

## 提供了两个显示项目

| 项目 ID | 名称 | 显示效果 |
| --- | --- | --- |
| `link_speed_aggregate` | 聚合链路速率 | 链路: 1 Gbps |
| `link_speed_count` | 聚合链路数 | 链路数: 1 |

默认只启用第一个。想同时显示链路数，把 `config.ini` 里改成：

```ini
plugin_display_item = link_speed_aggregate,link_speed_count
```

（改完需要重启 TrafficMonitor；也可以在任务栏窗口上右键 → 显示设置里勾选。）

## 配置：`plugins\LinkSpeedPlugin.ini`

插件首次加载会自动生成：

```ini
[settings]
interval_minutes=1     ; 采样间隔（分钟），1~1440，默认 1
include_virtual=0     ; 1 = 把虚拟网卡也计入聚合速率
log_samples=1         ; 1 = 每次采样追加一行日志
```

改完**不用重启** TrafficMonitor：插件每秒检查一次 ini 的修改时间，发现变化就当场重载，
新的间隔最迟 1 秒后生效（2026-12-01 加的自动重载，之前必须重启）。

## 采样日志：`plugins\LinkSpeedPlugin.log`

每次采样追加一行 `时间,聚合速率(bps),链路数`：

```
2026-11-28 10:15:28,1000000000,1
```

想关掉记录就把 `log_samples` 设为 0。

## 临时刷新

在 TrafficMonitor 任务栏窗口或主窗口上右键，菜单里有一项
**「立即刷新聚合链路」**，点了就立刻重新采样，不用等下一个 1 分钟周期。
鼠标悬停在任务栏窗口上，提示里也会列出每张网卡各自的速率和采样时间。

## 卸载

```powershell
powershell -ExecutionPolicy Bypass -File .\uninstall.ps1
```

或手动做三步：

1. 删除 `plugins\LinkSpeedPlugin.dll`（顺带 `LinkSpeedPlugin.ini` / `.log`）
2. 把 `config.ini` 里 `plugin_display_item = link_speed_aggregate` 改成空
3. 重启 TrafficMonitor

安装前的配置备份在 `config.ini.bak-<时间戳>`。

## 重新编译

需要 x64 版 MinGW-w64。自己去 [w64devkit Releases](https://github.com/skeeto/w64devkit/releases) 下个 x64 包解压，然后：

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Toolchain C:\path\to\w64devkit
```

编译器需要可写的临时目录；若 `%TEMP%` 无权限，先把 `TMP`/`TEMP` 指到工作区再跑，
否则会报 `Cannot create temporary file`。

脚本会编译出 `bin\LinkSpeedPlugin.dll`，校验 PE 头必须是 x64，
再用 `bin\host_test.exe` 走一遍「加载 DLL → 取接口 → 读项目」的自检，
自检报告写入 `bin\host_test_output.txt`。

换到别的目录编译时用 `-Toolchain <w64devkit 目录>` 指定编译器位置。

## 文件说明

| 文件 | 作用 |
| --- | --- |
| `src/LinkSpeedPlugin.cpp` | 插件本体（纯 Win32 API，不依赖 MFC/ATL） |
| `src/PluginInterface.h` | TrafficMonitor V1.86 官方插件接口头文件（原样复制） |
| `src/host_test.cpp` | 本地自检宿主，模拟主程序加载流程 |
| `build.ps1` | 编译 + 架构校验 + 自检 |
| `install.ps1` | 备份配置、放入 DLL、写入显示项、重启 TrafficMonitor |
| `apply-interval.ps1` | 管理员运行：停机 → 写 `interval_minutes` → 换新 DLL → 重启（`-Minutes 5` 可指定间隔，`-KeepDll` 只改配置） |
| `uninstall.ps1` | 移除插件并恢复配置项 |
| `docs/` | 任务栏效果截图 |

## 已知限制

- 接口按 1.86 的 API v7 编译；TrafficMonitor 若升级到接口有变化的版本，需要重新编译。
- 默认 1 分钟一采，期间拔插网线最多等 1 分钟；点「立即刷新」可马上重采。
- 「协商速率」是网卡与交换机协商出的理论带宽（如 1 Gbps），不是实时吞吐量；
  实时上下行速度仍看 TrafficMonitor 自带的上传/下载项目。
- 只统计虚拟网卡过滤名单之外的网卡，特殊虚拟化软件可把 `include_virtual` 设为 1 全量统计。
