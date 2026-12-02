# TrafficMonitor 1.86 x64 插件库

给 [TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor) **V1.86 x64**（插件 API v7）
用的插件集合，全部是纯 Win32 实现的 x64 DLL，放进 `plugins\` 目录即可。

![platform](https://img.shields.io/badge/platform-Windows%2010%2F11-blue)
![arch](https://img.shields.io/badge/arch-x64-lightgrey)
![tm](https://img.shields.io/badge/TrafficMonitor-1.86%20x64-green)

![任务栏效果](plugins/network/ip-location/docs/taskbar_ip_zoom.png)

## 插件清单

### 设备类 `plugins/devices/`

| 插件 | 目录 | 显示内容 | 数据来源 |
| --- | --- | --- | --- |
| **外设电量** `PeripheralBattery.dll` | [peripheral-battery](plugins/devices/peripheral-battery) | 键盘 100% / 鼠标 77% | 键盘 BLE 电池属性 + 罗技 HID++ |

### 网络类 `plugins/network/`

| 插件 | 目录 | 显示内容 | 数据来源 |
| --- | --- | --- | --- |
| **VPN 剩余流量** `XmrthTraffic.dll` | [vpn-traffic](plugins/network/vpn-traffic) | 流量 35.9G | Clash Verge 订阅链接 / 缓存 |
| **聚合链路速率** `LinkSpeedPlugin.dll` | [link-speed](plugins/network/link-speed) | 链路: 100 Mbps | 网卡协商速率之和（1 分钟采样） |
| **公网 IP 归属地** `IPLocationPlugin.dll` | [ip-location](plugins/network/ip-location) | IP: 1.2.3.4 (香港) | 公网 IP 查询 + 归属地，带手动刷新 |

---

## 安装（通则）

1. 把需要的 DLL 放进 `<TrafficMonitor 目录>\plugins\`（没有就新建）
2. `XmrthTraffic.dll` 旁边放一份 `XmrthTraffic.ini`（从 `XmrthTraffic.ini.example` 复制，留空 url 即自动读 Clash Verge）
3. `LinkSpeedPlugin.dll` 首次运行会在同目录生成 `LinkSpeedPlugin.ini`
4. 重启 TrafficMonitor
5. 右键任务栏窗口 → **显示设置** → 勾选要显示的项目

也可以直接改 `config.ini` 的 `[task_bar]` 段（**TrafficMonitor 退出状态下改**）：

```ini
plugin_display_item = Nut65Battery,LogiMouseBattery,XmrthTraffic,link_speed_aggregate,IPLocationPlugin
```

## 插件项 ID

| 项目 | ID | DLL |
| --- | --- | --- |
| 键盘电量 | `Nut65Battery` | PeripheralBattery.dll |
| 鼠标电量 | `LogiMouseBattery` | PeripheralBattery.dll |
| VPN 剩余流量 | `XmrthTraffic` | XmrthTraffic.dll |
| 聚合链路速率 | `link_speed_aggregate` | LinkSpeedPlugin.dll |
| 聚合链路数 | `link_speed_count` | LinkSpeedPlugin.dll |
| 公网 IP 归属地 | `IPLocationPlugin` | IPLocationPlugin.dll |

## 构建

需要 **x64 MinGW-w64**：[w64devkit](https://github.com/skeeto/w64devkit) 或 MSYS2 的
`mingw-w64-x86_64-gcc` 都行。

**外设电量 / VPN 流量**（`build.bat`，输出到 `dist\`）：

```bat
build.bat
```

或手动：

```bat
g++ -shared -O2 -static -static-libgcc -static-libstdc++ -Iinclude ^
    -o PeripheralBattery.dll plugins\devices\peripheral-battery\src\PeripheralBattery.cpp -lsetupapi -lhid

g++ -shared -O2 -static -static-libgcc -static-libstdc++ -Iinclude ^
    -o XmrthTraffic.dll plugins\network\vpn-traffic\src\XmrthTraffic.cpp -lwinhttp
```

**聚合链路速率 / 公网 IP**（自带 `build.ps1`，会校验 x64 并跑自检）：

```powershell
cd plugins\network\link-speed
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Toolchain C:\path\to\w64devkit

cd ..\ip-location\fork
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Toolchain C:\path\to\w64devkit
```

## 目录结构

```
include/PluginInterface.h          TrafficMonitor 插件接口（v7）
licenses/                          第三方许可
plugins/
├─ devices/
│  └─ peripheral-battery/           外设电量：src / release / docs
└─ network/
   ├─ vpn-traffic/                  VPN 剩余流量：src / release / docs / ini 示例
   ├─ link-speed/                   聚合链路速率：src / build.ps1 / install.ps1 / docs
   └─ ip-location/                  公网 IP 归属地：fork/src / fork/build.ps1 / probe / docs
build.bat                          构建前两个 C++ 插件
```

## 致谢

- [zhongyang219/TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor) — 插件接口
- [byLennert/IPLocation_for_TrafficMonitor](https://github.com/byLennert/IPLocation_for_TrafficMonitor) — 公网 IP 插件上游（MIT）
- [Heisenberg1159/TrafficMonitor-2.4G-Wireless-Battery](https://github.com/Heisenberg1159/TrafficMonitor-2.4G-Wireless-Battery) — 罗技 HID++ 协议参考（MIT）
- [dniminenn/sharkfin](https://github.com/dniminenn/sharkfin) — ROYUAN/LEKU 键盘协议文档

## License

插件代码采用 MIT。`include/PluginInterface.h` 来自 TrafficMonitor，遵循其原始许可；
详见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

## 已知限制

- 全部按 TrafficMonitor 1.86 的插件接口（API v7）编译，TM 升级后接口若有变化需要重编。
- 「协商速率」是网卡协商出的理论带宽，不是实时吞吐量。
- 外设电量只覆盖 NUT65 CU（蓝牙模式）键盘和罗技 HID++ 接收器鼠标。
- 公网 IP 插件的双屏 / 副屏、StartAllBack、x86 宿主未实测。
