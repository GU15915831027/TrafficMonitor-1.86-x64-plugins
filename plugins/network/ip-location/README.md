# IP Location —— TrafficMonitor 1.86 (x64) 插件（本地加「立即刷新」）

把当前公网 IPv4 和国家/地区显示在 TrafficMonitor 任务栏窗口里，并额外提供了一个
**「立即刷新 IP」** 命令，不用等 30 秒的自动轮询。

```
IP: 103.47.100.40 (香港)
```

上游是第三方开源插件 [byLennert/IPLocation_for_TrafficMonitor](https://github.com/byLennert/IPLocation_for_TrafficMonitor)。
官方 v1.1.0 没有刷新命令，所以这里基于它的源码做了一个小改动版：`1.1.0-dsh1`。

## 当前状态：已安装并生效（2026-12-01）

- 位置：`<TrafficMonitor 目录>\plugins\IPLocationPlugin.dll`
  （本地编译版 `1.1.0-dsh1`，932,864 字节，x64）
- 显示项：`config.ini` → `plugin_display_item = IPLocationPlugin,link_speed_aggregate`
- 显示标签：`[plugin_display_str_taskbar_window] IPLocationPlugin = "IP: "`
- 实测任务栏：`IP: 103.47.100.40 (香港)`，日志见 `plugins\IPLocationPlugin.log`

> 本机双屏，TM 的任务栏窗口画在**副屏**（DISPLAY1，x≥1920）的任务栏上。

## 怎么用「立即刷新 IP」

在任务栏上**右键点 IP 那一项**，菜单里会多出一个插件子菜单（名字是「IP Location」），
里面就是 **「立即刷新 IP」**：

- 点了以后提示（tooltip）里会立刻多一行 `手动刷新中…`；
- 大约 0.2~1 秒后 IP / 国家 / 更新时间刷新，挂起那行消失；
- 同时 `plugins\IPLocationPlugin.log` 里会多一条 `manual` 记录。

日志格式（每行一次查询）：

```
2026-12-01 16:40:29,auto,103.47.100.40,香港,icanhazip.com (3/3 一致)
2026-12-01 16:40:37,manual,103.47.100.40,香港,ipify.org (3/3 一致)
```

`auto` = 30 秒自动轮询；`manual` = 点了「立即刷新 IP」。这行日志就是验证按钮是否生效的最快办法。

## 相对官方 v1.1.0 改了什么

1. **新增插件命令**：`GetCommandCount / GetCommandName / GetCommandIcon / OnPluginCommand`
   → 菜单项「立即刷新 IP」，回车调用上游已有的 `ForceUpdate()`（唤醒轮询线程立即重查）。
2. **点击反馈**：命令触发后在 tooltip 末尾挂 `手动刷新中…`，新数据到达时自动消失。
3. **查询日志**：每次查询追加一行到 `plugins\IPLocationPlugin.log`（UTF-8，含 auto/manual 标记）。
4. **卸载安全**：见下面「为什么改了加载/卸载方式」。
5. 版本号改为 `1.1.0-dsh1`，说明文字改成中文并提到刷新命令。

## 为什么改了加载/卸载方式（重要）

上游用 `static CIPLocationPlugin instance;` + `std::thread`，在本机用 MinGW 静态链接编译后，
**DLL 卸载会死锁**：析构里 `join()` 线程发生在 `DllMain(DLL_PROCESS_DETACH)` 里，
而线程退出又要 DLL_THREAD_DETACH 的加载器锁，两边互等（最小复现：`probe/t.cpp` + `t_host.exe`，FreeLibrary 永久卡住）。

本地的处理：

- `DllMain` 里用 `GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN, ...)` 把模块钉住，进程退出前不会被真正卸载；
- 单例改成 `new` 出来的泄漏对象，析构永不执行；
- 于是卸载路径上没有 join、没有静态析构，`FreeLibrary` 0ms 返回，不会卡住 TrafficMonitor 退出。

代价：插件被停用后 DLL 仍留在进程地址空间里（只占内存，进程退出即回收）。实测 TM 连续重启多次无残留、无卡顿。

## 安装 / 升级

```powershell
$tm = 'C:\path\to\TrafficMonitor'
# 1) 完全退出 TrafficMonitor（托盘退出或 Stop-Process）
# 2) 放 DLL
Copy-Item .\fork\bin\IPLocationPlugin.dll "$tm\plugins\IPLocationPlugin.dll" -Force
# 3) 启动 TrafficMonitor.exe；显示项已在 config.ini 里，不需要再改
```

改 `config.ini` 必须在 TM 退出状态下做（TM 退出时会用内存里的配置覆盖文件）。改前备份在 `config.ini.bak-<时间戳>`。

## 重新编译

用的是项目里现成的 MinGW（w64devkit，和 LinkSpeedPlugin 共用）：

```powershell
cd .\fork
powershell -ExecutionPolicy Bypass -File .\build.ps1      # 默认用 ..\..\TrafficMonitor-LinkSpeed\.toolchain\kit\w64devkit
```

脚本会编出 `fork\bin\IPLocationPlugin.dll`（校验 PE 头 x64），再跑 `ip_host_test.exe` 自检：
导出函数、API v7、命令数量/名称、`OnPluginCommand` 后「更新时间」变新。自检报告写 `bin\ip_host_test_output.txt`。

源码在 `fork\src\`（`IPLocationPlugin.*`、`IPLocationItem.*`、`NetworkHelper.*`、`PluginInterface.h`），
改自上游 main 分支（MIT，`LICENSE` 一并保留）。上游原始源码备份在 `src-fork\`。

> 编译器临时目录：脚本会把 `TMP/TEMP` 指到 `fork\.tmp`，因为本机 `%TEMP%` 对当前用户不可写。

## 插件本身的行为（上游逻辑）

- 每次轮询并发查 3 个服务（`ipv4.icanhazip.com`、`api4.ipify.org`、`v4.ident.me`、
  `ipinfo.io/ip`、`api.ip.sb/ip` 轮换），取多数结果；全失败再试 `ipwho.is`。
- 成功一次后 30 秒再查；失败 10 秒后重试。点「立即刷新 IP」会打断这个等待。
- 国家/地区用 `ipwho.is`，失败回退 `ip-api.com`；同 IP 结果缓存。
- 国家没查到时显示 `(Unknown)`；查询失败显示 `Failed`，最后一次成功地址留在 tooltip 里。
- 走当前用户的系统代理 / PAC 设置。

## 已知限制

- 自动调宽需要 TM 1.86+（本机正好 1.86）。
- 「立即刷新」入口在 TM 的插件右键菜单里；本机双屏 + 合成点击环境没法自动化点开截图验证，
  但 TM 进程内已出现过 `manual` 日志（16:40:37），说明 TM→插件的命令链路是通的。
- 30 秒自动轮询是上游硬编码，没有配置项。

## 目录

| 路径 | 说明 |
| --- | --- |
| `fork/src/` | 本地改动版源码（上游 main + 刷新命令 + 日志 + 卸载安全） |
| `fork/build.ps1` | 编译 + x64 校验 + 自检（输出到 `fork/bin/`） |
| `probe/` | MinGW 线程卸载死锁的最小复现（`t.cpp` / `t3.cpp`） |
| `docs/taskbar_ip_zoom.png` | 任务栏效果截图 |
| `docs/display1_full.png` | 副屏整屏截图 |

上游原始代码和官方 v1.1.0 发布包不在本仓库，请到
[byLennert/IPLocation_for_TrafficMonitor](https://github.com/byLennert/IPLocation_for_TrafficMonitor) 下载。

## 在自己的机器上装

1. 编译前先准备 MinGW-w64（w64devkit）和 TrafficMonitor 1.86 x64。
2. `powershell -ExecutionPolicy Bypass -File .\fork\build.ps1`
3. 把 `fork\bin\IPLocationPlugin.dll` 放进 `<TrafficMonitor 目录>\plugins\`。
4. 在 `config.ini` 的 `[task_bar]` 里把 `plugin_display_item` 加上 `IPLocationPlugin`（TM 退出状态下改）。
5. 重启 TrafficMonitor。
