# TrafficMonitor 外设电量插件

给 [TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor) 用的外设电量插件：在任务栏/主窗口显示**维咖 NUT65 CU 键盘**和**罗技无线鼠标**的剩余电量。

![platform](https://img.shields.io/badge/platform-Windows%2010%2F11-blue)
![arch](https://img.shields.io/badge/arch-x64-lightgrey)
![tm](https://img.shields.io/badge/TrafficMonitor-1.86%20x64-green)

## 功能

| 显示项 | 数据来源 | 说明 |
|---|---|---|
| 键盘电量 | Windows 设备属性 `DEVPKEY_Device_BatteryLevel` | 键盘 BLE 固件实现的 GATT Battery Service（`0x180F`） |
| 鼠标电量 | 罗技接收器 HID++ 2.0 | feature `0x1000` 百分比；不支持时退到 `0x1001` 电压并按锂电曲线换算 |

- 每 5 秒在后台线程采样一次，不占用 TrafficMonitor 的 UI 线程
- 悬停提示显示原始电压（mV）和连接状态
- 设备不在线时显示「未连接」，不会显示过期数值

## 已知限制

**键盘电量只有在蓝牙模式下才读得到。**

NUT65 CU 是三模键盘，蓝牙和 2.4G 同一时间只有一路射频工作，且 2.4G 接收器：

- 没有暴露标准 HID Battery Strength（`0x0006:0x20`）
- 厂商私有 raw HID（`0xFF60:0x61`）的命令表里没有电量指令
- 没有任何主动上报

所以 2.4G 模式下系统里不存在这个数值，插件只能显示「未连接」。详情见 [docs/PROTOCOL.md](docs/PROTOCOL.md)。

**鼠标电量只支持罗技接收器（VID `0x046D`）的 HID++ 设备。** 蓝牙鼠标不在支持范围内。

**G Pro Wireless 的百分比是换算值。** 该型号固件只支持电压查询，插件用锂电放电曲线换算，和 G HUB 的数字可能有几个百分点差异；悬停提示里的 mV 是原始值。

## 构建

需要 MinGW-w64（x64）。用 [w64devkit](https://github.com/skeeto/w64devkit) 或 MSYS2 的 `mingw-w64-x86_64-gcc` 都可以。

```bat
g++ -shared -O2 -static -static-libgcc -static-libstdc++ -Iinclude ^
    -o PeripheralBattery.dll src\PeripheralBattery.cpp -lsetupapi -lhid
```

或者直接跑 `build.bat`。

## 安装

1. 把 `PeripheralBattery.dll` 放进 TrafficMonitor 所在目录的 `plugins` 子目录（没有就新建）
2. 重启 TrafficMonitor
3. 右键任务栏窗口 → **显示设置** → 勾选「键盘电量」「鼠标电量」

也可以直接写配置：`%APPDATA%\TrafficMonitor\config.ini` 的 `[task_bar]` 段：

```ini
plugin_display_item = Nut65Battery,LogiMouseBattery
```

## 插件项 ID

| 项目 | ID |
|---|---|
| 键盘电量 | `Nut65Battery` |
| 鼠标电量 | `LogiMouseBattery` |

## 相关文档

- [docs/PROTOCOL.md](docs/PROTOCOL.md) — 两个设备各自的取值方式和踩坑记录

## 致谢

- [zhongyang219/TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor) — 插件接口
- [Heisenberg1159/TrafficMonitor-2.4G-Wireless-Battery](https://github.com/Heisenberg1159/TrafficMonitor-2.4G-Wireless-Battery) — 罗技 HID++ 取电量的协议参考（MIT）
- [dniminenn/sharkfin](https://github.com/dniminenn/sharkfin) — ROYUAN/LEKU 键盘协议文档

## License

插件代码采用 MIT。`include/PluginInterface.h` 来自 TrafficMonitor，遵循其原始许可；详见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
