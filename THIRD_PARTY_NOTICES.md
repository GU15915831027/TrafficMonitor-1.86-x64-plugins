# 第三方许可

## include/PluginInterface.h

来自 [zhongyang219/TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor)，
版权归 Zhong Yang 所有，按项目原始许可分发。原始许可全文见
[licenses/TrafficMonitor-LICENSE.txt](licenses/TrafficMonitor-LICENSE.txt)。

该文件仅作为插件 ABI 声明使用，本项目未修改其内容。

## 罗技 HID++ 协议

`plugins/devices/peripheral-battery/src/PeripheralBattery.cpp` 中罗技部分的消息格式与 feature id 参考了
[Heisenberg1159/TrafficMonitor-2.4G-Wireless-Battery](https://github.com/Heisenberg1159/TrafficMonitor-2.4G-Wireless-Battery)
（MIT License）及其引用的公开协议资料。协议常量本身属于事实性信息，
本项目实现为独立编写。

## ROYUAN / LEKU 键盘协议

[plugins/devices/peripheral-battery/docs/PROTOCOL.md](plugins/devices/peripheral-battery/docs/PROTOCOL.md) 中关于键盘厂商通道的调查结论引用了
[dniminenn/sharkfin](https://github.com/dniminenn/sharkfin) 的 `docs/PROTOCOL.md`
（GPL-3.0-or-later）作为背景资料，仅作事实引用，未复制其代码。
