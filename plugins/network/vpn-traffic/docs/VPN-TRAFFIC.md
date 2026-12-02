# VPN 剩余流量：取值方式

## 背景

机场主站 `xmrth.lol` 套了 **SafeLine（长亭）WAF**，所有请求返回 468 + JS 挑战页：

```text
GET https://xmrth.lol/api/v1/guest/comm/config   -> 468 (challenge)
GET https://xmrth.lol/api/v1/passport/auth/login  -> 468 (challenge)
```

带浏览器 UA、直连源 IP 伪造 Host 都不行。所以插件不走主站 API，而是用**订阅链接**。

## 订阅链接能直接读

订阅域名 `cf.xmrth.one` 的 `/x/<token>` 路径不做 JS 挑战，只要 token 完整就返回 200：

```text
HTTP/1.1 200 OK
Content-Type: application/octet-stream
Subscription-Userinfo: upload=107658353932; download=17506829013; total=163757162496; expire=1801238400
```

- `upload` / `download` / `total`：字节
- `expire`：Unix 秒

token 不完整时（例如少了后半段）会返回 `422 Unprocessable Entity`，响应体为空且带
`sl-session` cookie——这是面板/WAF 返回的错误，不是网络问题。

## 链接每天变 → 读 Clash Verge

订阅链接会轮换，写死 URL 必然失效。Clash Verge（Rev）把当前配置和缓存写在：

```text
%APPDATA%\io.github.clash-verge-rev.clash-verge-rev\profiles.yaml
```

结构（节选）：

```yaml
current: R2KTrYgg8Yyu
items:
- uid: R2KTrYgg8Yyu
  type: remote
  name: xmrth1.net.yaml
  file: R2KTrYgg8Yyu.yaml
  url: https://cf.xmrth.one/x/04l0qyimg341-cdf283ad?clash=1&neo=0&dns=1&ipv6=1
  extra:
    upload: 107654908083
    download: 17501688867
    total: 163757162496
    expire: 1801238400
  updated: 1795961965
```

插件按行解析：先找 `current`，再找对应 `- uid:` 块里的 `url` 和 `extra.*`。
当前配置不是远程订阅时，退而取第一个带 `url` 的远程配置。

## 取值优先级

1. **HTTP GET 当前 `url`**，解析 `Subscription-Userinfo`
2. HTTP 失败（URL 刚轮换、WAF 临时拦截、网络不通）→ 用 `extra` 缓存值
3. 都没有 → 显示「读取失败」，悬停提示具体原因

每轮都重新读 `profiles.yaml`，所以 Clash Verge 刷新订阅后，插件下一轮自动用新链接。

## 配置

```ini
[settings]
url=                 ; 留空自动；填了就固定用它，不再读 Clash Verge
clash_profiles=      ; 手动指定 profiles.yaml
interval_minutes=30  ; 5-1440
```

## 限制

- 依赖本机安装 Clash Verge（Rev）。用别的客户端需要手动填 `url`，或者改解析逻辑。
- 数据新鲜度受刷新间隔限制，默认 30 分钟；Clash Verge 自身是 1440 分钟。
- 只读，不改任何配置，也不需要账号密码。
