# 协议与取值方式

记录两个设备各自「电量到底存在哪里」，以及为什么 2.4G 键盘读不到。

## 维咖 NUT65 CU 键盘

### 设备身份

2.4G 接收器：

- VID/PID：`342D:E545`
- Product String：`NUT65 CU 2.4G`
- Manufacturer：`LEKU`

蓝牙：设备名 `NUT65 CU BT1`，地址形如 `C0:06:54:00:F6:21`，走标准 HOGP
（`0x1812`）暴露键盘/鼠标/多媒体集合。

### 2.4G 模式下为什么读不到

接收器暴露的 HID 集合：

| Usage Page:Usage | 用途 |
|---|---|
| `0001:06` | 键盘 |
| `0001:02` | 鼠标 |
| `000C:01` | 多媒体键 |
| `0001:80` | 系统控制 |
| `0001:00` | 厂商自定义（64 字节） |
| `FF60:61` | 厂商 raw HID（33 字节，改键/灯效用） |

没有 `0006:20`（Battery Strength），Windows 设备树里也没有键盘电池节点。

官方网页驱动（`weikavnut65cu.hsgaming.cn`）走 `FF60:61`，报文格式为
`[0, cmd, args...]`，命令表只有 `1–21` 和 `33`：协议版本、读写按键、灯效、
宏、恢复出厂、进 Bootloader，**没有电量命令**，UI 里也没有电量显示。

实测：VIA 版本查询、ROYUAN `0x8F` identify、`0xAA` 帧均无回包；被动监听
6 秒无任何主动上报。

### 蓝牙模式下

Windows 在 `BTHLE\DEV_<addr>` 设备节点上写入
`DEVPKEY_Device_BatteryLevel`（`{104EA319-6EE2-4701-BD47-8DDBF425BBE5}, 2`），
值类型为 `VT_I4`，单位百分比。

插件用 `SetupDiGetClassDevs(NULL, ..., DIGCF_ALLCLASSES | DIGCF_PRESENT)`
枚举设备，按友好名包含 `NUT65` 匹配，再读上述属性。

### 为什么不能两种模式并存

三模开关同一时间只给一路射频供电：2.4G 模式下蓝牙节点会从系统里消失，
BLE 连接断开。所以「2.4G 打字 + 蓝牙读电量」在硬件上不成立。

## 罗技 G Pro Wireless

### 通道

Lightspeed 接收器 `046D:C539`，厂商集合 `FF00:01`（7 字节短报文）和
`FF00:02`（20 字节长报文）。插件只使用后者。

### HID++ 2.0

请求 20 字节，report id `0x11`：

```
[0]  0x11
[1]  device index
[2]  feature index
[3]  (function & 0xF0) | 0x08     // swId = 8
[4..19]  参数
```

响应同样 20 字节，`[2]` 回显 feature index，`[3] & 0x0F == 8` 才是应答；
`[2] == 0x8F` 是 HID++ 错误帧。device index 按 `1, 2, 0xFF` 顺序探测。

feature 解析：根 feature `0x0000` function 0，参数为 feature id 两个字节
（大端），返回该设备上的 feature index（0 表示不支持）。

### 电量

| feature | 含义 | 返回 |
|---|---|---|
| `0x1000` | BATTERY_LEVEL_STATUS | `payload[0]` 百分比，`payload[2]` 充电状态（1/2/4 为充电中） |
| `0x1001` | BATTERY_VOLTAGE | `payload[0..1]` 电压 mV（大端） |

G Pro Wireless 实测：

```
dev 01: 0x1000 index = 0        // 不支持百分比
feature 0x0005 index = 3        // 设备名
  name: G Pro Wireless G
feature 0x1001 index = 6        // 支持电压
  voltage: 3974 mV
```

### 电压换算

电量插件里用分段线性的锂电放电曲线把 mV 换算成百分比：

| mV | % | mV | % |
|---|---|---|---|
| 4200 | 100 | 3800 | 45 |
| 4150 | 97 | 3750 | 35 |
| 4100 | 93 | 3700 | 26 |
| 4050 | 88 | 3650 | 17 |
| 4000 | 82 | 3600 | 9 |
| 3950 | 74 | 3550 | 4 |
| 3900 | 65 | 3500 | 1 |
| 3850 | 55 | 3400 | 0 |

这是近似值，罗技的百分比算法未公开。3974 mV 换算结果约 77%。
