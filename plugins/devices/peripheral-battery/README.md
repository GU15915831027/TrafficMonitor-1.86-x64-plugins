# 外设电量 —— PeripheralBattery

在 TrafficMonitor 任务栏显示**键盘和鼠标的电量**，数据直接来自系统设备属性和厂商 HID 协议，
不需要装厂商驱动、也不联网。

| 显示项 | 数据来源 | 说明 |
| --- | --- | --- |
| 键盘电量 | `DEVPKEY_Device_BatteryLevel` | 键盘 BLE 固件实现的 GATT Battery Service（`0x180F`） |
| 鼠标电量 | 罗技接收器 HID++ 2.0 | feature `0x1000` 百分比；不支持时退到 `0x1001` 电压并按锂电曲线换算 |

- 键盘每 5 秒采样，鼠标每 60 秒（鼠标空闲会深度休眠，失败时保留最近读数并重试）
- 悬停提示显示连接状态和原始电压（mV）

## 插件项 ID

| 项目 | ID |
| --- | --- |
| 键盘电量 | `Nut65Battery` |
| 鼠标电量 | `LogiMouseBattery` |

## 构建

```bat
g++ -shared -O2 -static -static-libgcc -static-libstdc++ -Iinclude ^
    -o PeripheralBattery.dll plugins\devices\peripheral-battery\src\PeripheralBattery.cpp -lsetupapi -lhid
```

仓库根目录的 `build.bat` 也会一起编译它（输出到 `dist\`），预编译产物见 `release\PeripheralBattery.dll`。

## 安装

把 `PeripheralBattery.dll` 放进 `<TrafficMonitor 目录>\plugins\`，重启 TrafficMonitor，
然后在任务栏窗口右键 → 显示设置 → 勾选「键盘电量」「鼠标电量」。

## 已知限制

- 键盘电量只有在**蓝牙模式**下才读得到。NUT65 CU 的三模开关同一时间只给一路射频供电，
  2.4G 接收器也没有暴露标准 HID 电量集合，厂商 raw HID 命令表里同样没有电量指令。
- 鼠标只支持罗技接收器（VID `0x046D`）的 HID++ 设备；蓝牙鼠标不在范围内。
- G Pro Wireless 固件只支持电压查询，百分比由放电曲线换算，和 G HUB 可能有几个百分点差异。

详见 [docs/PROTOCOL.md](docs/PROTOCOL.md)。
