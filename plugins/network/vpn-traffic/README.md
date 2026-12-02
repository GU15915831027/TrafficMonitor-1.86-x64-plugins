# VPN 剩余流量 —— XmrthTraffic

在 TrafficMonitor 任务栏显示**机场订阅的剩余流量**，例如 `流量 35.9G`。

从本机 Clash Verge 的 `profiles.yaml` 读取**当前订阅链接**，请求后解析响应头：

```
Subscription-Userinfo: upload=..; download=..; total=..; expire=..
```

任务栏显示剩余流量，悬停显示总量、已用、到期时间和数据新鲜度。

## 为什么读 Clash Verge 而不是写死链接

这类机场的订阅链接每天会变，写死的 URL 很快就会失效。Clash Verge 每次刷新订阅都会更新
`profiles.yaml` 里的 `url` 和 `extra`（upload/download/total/expire），插件每轮重新读它，
自然就跟上了。

取值优先级：

1. HTTP 拉取当前订阅链接 → 最新的 `Subscription-Userinfo`
2. 拉取失败（链接刚轮换、WAF 拦截等）→ 退回 `profiles.yaml` 里的 `extra` 缓存值
3. 两者都没有 → 显示「读取失败」

**不需要账号密码**：订阅 token 只从本机 Clash Verge 配置读取，插件不保存、不上传。

## 配置

`XmrthTraffic.ini`（放在插件 DLL 同目录）：

```ini
[settings]
; 留空则自动读 Clash Verge；也可以钉死一个链接
url=
; 可选：手动指定 profiles.yaml 路径
clash_profiles=
; 刷新间隔（分钟，5–1440）
interval_minutes=30
```

从 `XmrthTraffic.ini.example` 复制一份改名即可。

## 插件项 ID

| 项目 | ID |
| --- | --- |
| VPN 剩余流量 | `XmrthTraffic` |

## 构建

```bat
g++ -shared -O2 -static -static-libgcc -static-libstdc++ -Iinclude ^
    -o XmrthTraffic.dll plugins\network\vpn-traffic\src\XmrthTraffic.cpp -lwinhttp
```

仓库根目录的 `build.bat` 也会一起编译它（输出到 `dist\`），预编译产物见 `release\XmrthTraffic.dll`。

## 安装

1. `XmrthTraffic.dll` 放进 `<TrafficMonitor 目录>\plugins\`
2. 同目录放一份 `XmrthTraffic.ini`（或留空 url 直接自动读 Clash Verge）
3. 重启 TrafficMonitor，在任务栏窗口右键 → 显示设置 → 勾选「VPN 剩余流量」

## 已知限制

- 依赖本机安装 Clash Verge（Rev）。用别的客户端需要手动填 `url`，或者改解析逻辑。

详见 [docs/VPN-TRAFFIC.md](docs/VPN-TRAFFIC.md)。
