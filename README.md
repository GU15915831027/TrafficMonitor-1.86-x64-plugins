# TrafficMonitor 插件集

给 [TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor) 用的两个 x64 插件：

| 插件 | 显示内容 | 数据来源 |
|---|---|---|
| **外设电量** `PeripheralBattery.dll` | 键盘 100% / 鼠标 77% | 键盘 BLE 电池属性 + 罗技 HID++ |
| **VPN 剩余流量** `XmrthTraffic.dll` | 流量 35.9G | Clash Verge 订阅链接 / 缓存 |

![platform](https://img.shields.io/badge/platform-Windows%2010%2F11-blue)
![arch](https://img.shields.io/badge/arch-x64-lightgrey)
![tm](https://img.shields.io/badge/TrafficMonitor-1.86%20x64-green)

---

## 插件一：外设电量

| 显示项 | 数据来源 | 说明 |
|---|---|---|
| 键盘电量 | `DEVPKEY_Device_BatteryLevel` | 键盘 BLE 固件实现的 GATT Battery Service（`0x180F`） |
| 鼠标电量 | 罗技接收器 HID++ 2.0 | feature `0x1000` 百分比；不支持时退到 `0x1001` 电压并按锂电曲线换算 |

- 键盘每 5 秒采样，鼠标每 60 秒（鼠标空闲会深度休眠，失败时保留最近读数并重试）
- 悬停提示显示连接状态和原始电压（mV）

**已知限制**

- 键盘电量只有在**蓝牙模式**下才读得到。NUT65 CU 的三模开关同一时间只给一路射频供电，2.4G 接收器也没有暴露标准 HID 电量集合，厂商 raw HID 命令表里同样没有电量指令。
- 鼠标只支持罗技接收器（VID `0x046D`）的 HID++ 设备；蓝牙鼠标不在范围内。
- G Pro Wireless 固件只支持电压查询，百分比由放电曲线换算，和 G HUB 可能有几个百分点差异。

详见 [docs/PROTOCOL.md](docs/PROTOCOL.md)。

---

## 插件二：VPN 剩余流量

从本机 Clash Verge 的 `profiles.yaml` 读取**当前订阅链接**，请求后解析响应头：

```
Subscription-Userinfo: upload=..; download=..; total=..; expire=..
```

任务栏显示剩余流量，悬停显示总量、已用、到期时间和数据新鲜度。

**为什么读 Clash Verge 而不是写死链接**

这类机场的订阅链接每天会变，写死的 URL 很快就会失效。Clash Verge 每次刷新订阅都会更新
`profiles.yaml` 里的 `url` 和 `extra`（upload/download/total/expire），插件每轮重新读它，
自然就跟上了。

取值优先级：

1. HTTP 拉取当前订阅链接 → 最新的 `Subscription-Userinfo`
2. 拉取失败（链接刚轮换、WAF 拦截等）→ 退回 `profiles.yaml` 里的 `extra` 缓存值
3. 两者都没有 → 显示「读取失败」

**不需要账号密码**：订阅 token 只从本机 Clash Verge 配置读取，插件不保存、不上传。

配置 `XmrthTraffic.ini`（放在插件 DLL 同目录）：

```ini
[settings]
; 留空则自动读 Clash Verge；也可以钉死一个链接
url=
; 可选：手动指定 profiles.yaml 路径
clash_profiles=
; 刷新间隔（分钟，5–1440）
interval_minutes=30
```

详见 [docs/VPN-TRAFFIC.md](docs/VPN-TRAFFIC.md)。

---

## 构建

需要 MinGW-w64（x64），[w64devkit](https://github.com/skeeto/w64devkit) 或 MSYS2 的
`mingw-w64-x86_64-gcc` 都可以。直接跑 `build.bat`，或手动：

```bat
g++ -shared -O2 -static -static-libgcc -static-libstdc++ -Iinclude ^
    -o PeripheralBattery.dll src\PeripheralBattery.cpp -lsetupapi -lhid

g++ -shared -O2 -static -static-libgcc -static-libstdc++ -Iinclude ^
    -o XmrthTraffic.dll src\XmrthTraffic.cpp -lwinhttp
```

## 安装

1. 把需要的 DLL 放进 TrafficMonitor 目录下的 `plugins` 子目录（没有就新建）
2. `XmrthTraffic.dll` 旁边放一份 `XmrthTraffic.ini.example` 改名为 `XmrthTraffic.ini`（或留空 url 直接自动）
3. 重启 TrafficMonitor
4. 右键任务栏窗口 → **显示设置** → 勾选「键盘电量」「鼠标电量」「VPN 剩余流量」

也可以直接写 `%APPDATA%\TrafficMonitor\config.ini` 的 `[task_bar]` 段：

```ini
plugin_display_item = Nut65Battery,LogiMouseBattery,XmrthTraffic
```

## 插件项 ID

| 项目 | ID | DLL |
|---|---|---|
| 键盘电量 | `Nut65Battery` | PeripheralBattery.dll |
| 鼠标电量 | `LogiMouseBattery` | PeripheralBattery.dll |
| VPN 剩余流量 | `XmrthTraffic` | XmrthTraffic.dll |

## 致谢

- [zhongyang219/TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor) — 插件接口
- [Heisenberg1159/TrafficMonitor-2.4G-Wireless-Battery](https://github.com/Heisenberg1159/TrafficMonitor-2.4G-Wireless-Battery) — 罗技 HID++ 协议参考（MIT）
- [dniminenn/sharkfin](https://github.com/dniminenn/sharkfin) — ROYUAN/LEKU 键盘协议文档

## License

插件代码采用 MIT。`include/PluginInterface.h` 来自 TrafficMonitor，遵循其原始许可；
详见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
