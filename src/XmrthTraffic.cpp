// TrafficMonitor 插件：VPN 剩余流量
//
// 数据来源（按优先级）：
//   1. HTTP GET Clash Verge 当前配置里记录的订阅链接，读响应头 Subscription-Userinfo
//      （数值最新；链接每天会变，所以每轮都重新读 profiles.yaml）
//   2. Clash Verge profiles.yaml 里缓存的 extra.upload/download/total/expire
//      （HTTP 失败或被 WAF 拦时兜底，至少和 Clash Verge 上次刷新一样新）
//
// 不需要账号密码；订阅链接只从本机 Clash Verge 配置读取，不上传不外传。
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <string>
#include <vector>
#include <atomic>
#include <mutex>
#include <thread>
#include <chrono>
#include <cwctype>
#include <cstdio>
#include "PluginInterface.h"

//////////////////////////////////////////////////////////////////////////
// 基础路径 / 配置

static std::wstring ModuleDir()
{
    static std::wstring dir;
    if (!dir.empty()) return dir;
    wchar_t path[MAX_PATH] = {};
    HMODULE mod = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        (LPCWSTR)&ModuleDir, &mod) && GetModuleFileNameW(mod, path, MAX_PATH))
    {
        std::wstring p(path);
        size_t pos = p.find_last_of(L"\\/");
        dir = (pos == std::wstring::npos) ? L"" : p.substr(0, pos + 1);
    }
    return dir;
}

struct Config
{
    std::wstring url;              // 手动指定订阅链接；留空则自动读 Clash Verge
    std::wstring profiles_path;    // 手动指定 profiles.yaml；留空自动找
    int interval_minutes = 30;
};

static Config LoadConfig()
{
    Config cfg;
    std::wstring ini = ModuleDir() + L"XmrthTraffic.ini";
    wchar_t buf[2048] = {};
    GetPrivateProfileStringW(L"settings", L"url", L"", buf, 2048, ini.c_str());
    cfg.url = buf;
    ZeroMemory(buf, sizeof(buf));
    GetPrivateProfileStringW(L"settings", L"clash_profiles", L"", buf, 2048, ini.c_str());
    cfg.profiles_path = buf;
    cfg.interval_minutes = (int)GetPrivateProfileIntW(L"settings", L"interval_minutes", 30, ini.c_str());
    if (cfg.interval_minutes < 5) cfg.interval_minutes = 5;
    if (cfg.interval_minutes > 1440) cfg.interval_minutes = 1440;
    return cfg;
}

static void AppendLog(const std::wstring& msg)
{
    static std::wstring path;
    static bool inited = false;
    if (!inited) { inited = true; path = ModuleDir() + L"XmrthTraffic.log"; }
    if (path.empty()) return;

    int len = WideCharToMultiByte(CP_UTF8, 0, msg.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return;
    std::string utf8(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, msg.c_str(), -1, &utf8[0], len, nullptr, nullptr);

    HANDLE f = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr,
        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD wrote = 0;
    WriteFile(f, utf8.c_str(), (DWORD)strlen(utf8.c_str()), &wrote, nullptr);
    WriteFile(f, "\r\n", 2, &wrote, nullptr);
    CloseHandle(f);
}

//////////////////////////////////////////////////////////////////////////
// Clash Verge profiles.yaml

struct ProfileData
{
    bool found = false;
    std::wstring url;
    unsigned long long upload = 0;
    unsigned long long download = 0;
    unsigned long long total = 0;
    long long expire = 0;
    long long updated = 0;
};

static std::wstring GetEnv(const wchar_t* name)
{
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(name, buf, MAX_PATH);
    return n > 0 ? std::wstring(buf) : std::wstring();
}

static std::wstring FindProfiles()
{
    std::vector<std::wstring> cands;
    std::wstring appdata = GetEnv(L"APPDATA");
    std::wstring local = GetEnv(L"LOCALAPPDATA");
    if (!appdata.empty())
    {
        cands.push_back(appdata + L"\\io.github.clash-verge-rev.clash-verge-rev\\profiles.yaml");
        cands.push_back(appdata + L"\\clash-verge\\profiles.yaml");
        cands.push_back(appdata + L"\\clash-verge-rev\\profiles.yaml");
    }
    if (!local.empty())
        cands.push_back(local + L"\\io.github.clash-verge-rev.clash-verge-rev\\profiles.yaml");
    for (auto& c : cands)
        if (GetFileAttributesW(c.c_str()) != INVALID_FILE_ATTRIBUTES)
            return c;
    return L"";
}

static std::wstring ReadAllText(const std::wstring& path)
{
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return L"";
    LARGE_INTEGER size = {};
    std::string data;
    if (GetFileSizeEx(f, &size) && size.QuadPart > 0 && size.QuadPart < 8 * 1024 * 1024)
    {
        data.resize((size_t)size.QuadPart);
        DWORD read = 0;
        ReadFile(f, &data[0], (DWORD)data.size(), &read, nullptr);
        data.resize(read);
    }
    CloseHandle(f);
    if (data.empty()) return L"";

    int len = MultiByteToWideChar(CP_UTF8, 0, data.c_str(), (int)data.size(), nullptr, 0);
    if (len <= 0) return L"";
    std::wstring w(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, data.c_str(), (int)data.size(), &w[0], len);
    return w;
}

static std::wstring Trim(const std::wstring& s)
{
    size_t a = s.find_first_not_of(L" \t\r\n");
    size_t b = s.find_last_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    return s.substr(a, b - a + 1);
}

static std::wstring Unquote(const std::wstring& s)
{
    if (s.size() >= 2 && ((s.front() == L'"' && s.back() == L'"') || (s.front() == L'\'' && s.back() == L'\'')))
        return s.substr(1, s.size() - 2);
    return s;
}

static std::wstring ValueOf(const std::wstring& line, const wchar_t* key)
{
    std::wstring t = Trim(line);
    if (t.compare(0, wcslen(key), key) != 0) return L"";
    t = Trim(t.substr(wcslen(key)));
    if (t.empty() || t[0] != L':') return L"";
    t = Trim(t.substr(1));
    return Unquote(t);
}

static bool ToNumber(const std::wstring& s, unsigned long long& out)
{
    if (s.empty()) return false;
    unsigned long long v = 0;
    bool any = false;
    for (wchar_t c : s)
    {
        if (c >= L'0' && c <= L'9') { v = v * 10 + (c - L'0'); any = true; }
        else break;
    }
    out = v;
    return any;
}

static ProfileData ParseProfiles(const std::wstring& path)
{
    ProfileData pd;
    std::wstring text = ReadAllText(path);
    if (text.empty()) return pd;

    std::wstring current;
    std::vector<std::wstring> lines;
    size_t pos = 0;
    while (pos <= text.size())
    {
        size_t e = text.find(L'\n', pos);
        if (e == std::wstring::npos) { lines.push_back(text.substr(pos)); break; }
        lines.push_back(text.substr(pos, e - pos));
        pos = e + 1;
    }

    for (auto& l : lines)
    {
        std::wstring v = ValueOf(l, L"current");
        if (!v.empty()) { current = v; break; }
    }

    bool inCurrent = false;
    bool inExtra = false;
    ProfileData fallback;
    bool inFallback = false;

    for (auto& raw : lines)
    {
        std::wstring line = Trim(raw);
        if (line.empty() || line[0] == L'#') continue;

        if (line.compare(0, 5, L"- uid") == 0)
        {
            std::wstring uid = ValueOf(line.substr(1), L"uid");
            inCurrent = (!current.empty() && uid == current);
            inFallback = false;
            inExtra = false;
            continue;
        }

        if (inCurrent)
        {
            if (line.compare(0, 4, L"url:") == 0)
                pd.url = ValueOf(line, L"url");
            else if (line.compare(0, 6, L"extra:") == 0)
                inExtra = true;
            else if (inExtra)
            {
                unsigned long long n = 0;
                std::wstring v;
                if (line.compare(0, 6, L"upload") == 0 && ToNumber(ValueOf(line, L"upload"), n)) pd.upload = n;
                else if (line.compare(0, 8, L"download") == 0 && ToNumber(ValueOf(line, L"download"), n)) pd.download = n;
                else if (line.compare(0, 5, L"total") == 0 && ToNumber(ValueOf(line, L"total"), n)) pd.total = n;
                else if (line.compare(0, 6, L"expire") == 0 && ToNumber(ValueOf(line, L"expire"), n)) pd.expire = (long long)n;
            }
            else if (line.compare(0, 7, L"updated") == 0)
            {
                unsigned long long n = 0;
                if (ToNumber(ValueOf(line, L"updated"), n)) pd.updated = (long long)n;
            }
        }
        else if (!pd.url.empty())
        {
            // 当前配置不是远程订阅时，退而取第一个带链接的远程配置
            if (!inFallback && line.compare(0, 4, L"url:") == 0)
            {
                fallback.url = ValueOf(line, L"url");
                inFallback = true;
            }
            else if (inFallback && line.compare(0, 6, L"total") == 0)
            {
                unsigned long long n = 0;
                if (ToNumber(ValueOf(line, L"total"), n)) fallback.total = n;
            }
        }
    }

    if (pd.url.empty() && !fallback.url.empty())
    {
        pd.url = fallback.url;
        pd.total = fallback.total;
    }
    pd.found = !pd.url.empty() || pd.total > 0;
    return pd;
}

//////////////////////////////////////////////////////////////////////////
// HTTP

struct Usage
{
    bool ok = false;
    unsigned long long upload = 0;
    unsigned long long download = 0;
    unsigned long long total = 0;
    long long expire = 0;
    int http_status = 0;
    std::wstring error;
};

static bool HttpGetHeader(const std::wstring& url, const wchar_t* header_name, std::wstring& value, int& status)
{
    URL_COMPONENTS uc = {};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {};
    wchar_t path[2048] = {};
    uc.lpszHostName = host;
    uc.dwHostNameLength = 255;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 2047;

    if (!WinHttpCrackUrl(url.c_str(), (DWORD)url.size(), 0, &uc))
        return false;

    bool secure = uc.nScheme == INTERNET_SCHEME_HTTPS;
    HINTERNET session = WinHttpOpen(L"clash-verge/v1.6.4", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return false;
    WinHttpSetTimeouts(session, 8000, 8000, 8000, 15000);

    bool ok = false;
    HINTERNET connect = WinHttpConnect(session, host, uc.nPort, 0);
    if (connect)
    {
        HINTERNET request = WinHttpOpenRequest(connect, L"GET", path, nullptr,
            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
            secure ? WINHTTP_FLAG_SECURE : 0);
        if (request)
        {
            if (WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                WinHttpReceiveResponse(request, nullptr))
            {
                DWORD code = 0, size = sizeof(code);
                WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                    WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX);
                status = (int)code;

                wchar_t buf[1024] = {};
                DWORD len = sizeof(buf);
                if (WinHttpQueryHeaders(request, WINHTTP_QUERY_CUSTOM, header_name,
                    buf, &len, WINHTTP_NO_HEADER_INDEX))
                {
                    value.assign(buf, len / sizeof(wchar_t));
                    while (!value.empty() && (value.back() == L'\0' || value.back() == L'\r' || value.back() == L'\n'))
                        value.pop_back();
                    ok = true;
                }
            }
            WinHttpCloseHandle(request);
        }
        WinHttpCloseHandle(connect);
    }
    WinHttpCloseHandle(session);
    return ok;
}

static void ParseUserinfo(const std::wstring& text, Usage& u)
{
    std::wstring lower = text;
    for (auto& c : lower) c = towlower(c);

    const wchar_t* names[] = { L"upload", L"download", L"total", L"expire" };
    unsigned long long* dests[] = { &u.upload, &u.download, &u.total, (unsigned long long*)&u.expire };

    for (int i = 0; i < 4; ++i)
    {
        size_t p = lower.find(names[i]);
        if (p == std::wstring::npos) continue;
        p += wcslen(names[i]);
        while (p < text.size() && (text[p] == L' ' || text[p] == L'=' || text[p] == L';')) ++p;
        unsigned long long v = 0;
        size_t q = p;
        bool any = false;
        while (q < text.size() && text[q] >= L'0' && text[q] <= L'9') { v = v * 10 + (text[q] - L'0'); ++q; any = true; }
        if (any) *dests[i] = v;
    }
    u.ok = u.total > 0;
}

//////////////////////////////////////////////////////////////////////////
// 采样

struct Snapshot
{
    Usage usage;
    bool from_cache = false;      // true: 用的是 Clash Verge 缓存值
    std::wstring updated;         // 展示用的时间
    std::wstring error;
};

static std::mutex g_mutex;
static Snapshot g_snapshot;
static std::thread g_worker;
static std::atomic<bool> g_stop{ false };
static std::atomic<bool> g_started{ false };

static std::wstring FormatGB(unsigned long long bytes)
{
    double gb = (double)bytes / (1024.0 * 1024.0 * 1024.0);
    wchar_t buf[64] = {};
    if (gb >= 100.0) swprintf(buf, 64, L"%.0f", gb);
    else swprintf(buf, 64, L"%.1f", gb);
    return std::wstring(buf) + L"G";
}

static std::wstring FormatDateTime(long long unix_seconds)
{
    if (unix_seconds <= 0) return L"—";
    ULARGE_INTEGER ull;
    ull.QuadPart = ((unsigned long long)unix_seconds + 11644473600ULL) * 10000000ULL;
    FILETIME ft;
    ft.dwLowDateTime = ull.LowPart;
    ft.dwHighDateTime = ull.HighPart;
    SYSTEMTIME st;
    if (!FileTimeToSystemTime(&ft, &st)) return L"—";
    SYSTEMTIME local;
    if (!SystemTimeToTzSpecificLocalTime(nullptr, &st, &local)) local = st;
    wchar_t buf[32] = {};
    swprintf(buf, 32, L"%02d-%02d %02d:%02d", local.wMonth, local.wDay, local.wHour, local.wMinute);
    return buf;
}

static void WorkerLoop()
{
    while (!g_stop.load())
    {
        Config cfg = LoadConfig();

        std::wstring profiles = cfg.profiles_path.empty() ? FindProfiles() : cfg.profiles_path;
        ProfileData pd;
        if (!profiles.empty()) pd = ParseProfiles(profiles);

        std::wstring url = !cfg.url.empty() ? cfg.url : pd.url;

        Usage u;
        bool from_cache = false;
        std::wstring updated;

        if (!url.empty())
        {
            std::wstring value;
            int status = 0;
            if (HttpGetHeader(url, L"Subscription-Userinfo", value, status))
            {
                u.http_status = status;
                ParseUserinfo(value, u);
                if (u.ok)
                {
                    SYSTEMTIME t;
                    GetLocalTime(&t);
                    wchar_t buf[32] = {};
                    swprintf(buf, 32, L"%02d:%02d", t.wHour, t.wMinute);
                    updated = buf;
                }
            }
            else
            {
                u.http_status = status;
            }
        }

        if (!u.ok && pd.total > 0)
        {
            u.ok = true;
            u.upload = pd.upload;
            u.download = pd.download;
            u.total = pd.total;
            u.expire = pd.expire;
            from_cache = true;
            updated = FormatDateTime(pd.updated);
        }

        if (!u.ok)
        {
            if (profiles.empty()) u.error = L"没找到 Clash Verge 的 profiles.yaml";
            else if (url.empty()) u.error = L"Clash Verge 当前配置里没有订阅链接";
            else u.error = L"HTTP " + std::to_wstring(u.http_status) + L"，拿不到流量数据";
        }

        {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_snapshot.usage = u;
            g_snapshot.from_cache = from_cache;
            g_snapshot.updated = updated;
            g_snapshot.error = u.error;
        }

        {
            wchar_t logbuf[512] = {};
            if (u.ok)
            {
                unsigned long long used = u.upload + u.download;
                unsigned long long remain = u.total > used ? u.total - used : 0;
                swprintf(logbuf, 512, L"ok source=%ls used=%llu total=%llu remain=%llu expire=%lld",
                    from_cache ? L"clash-cache" : L"http", used, u.total, remain, u.expire);
            }
            else
            {
                swprintf(logbuf, 512, L"fail status=%d err=%ls", u.http_status, u.error.c_str());
            }
            AppendLog(logbuf);
        }

        for (int i = 0; i < cfg.interval_minutes * 60 && !g_stop.load(); ++i)
            std::this_thread::sleep_for(std::chrono::seconds(1));
    }
}

//////////////////////////////////////////////////////////////////////////

class CItem : public IPluginItem
{
public:
    const wchar_t* GetItemName() const override { return L"VPN 剩余流量"; }
    const wchar_t* GetItemId() const override { return L"XmrthTraffic"; }
    const wchar_t* GetItemLableText() const override { return L"流量"; }
    const wchar_t* GetItemValueText() const override { return m_value.c_str(); }
    const wchar_t* GetItemValueSampleText() const override { return L"999.9G"; }
    void Set(const std::wstring& v) { m_value = v; }
private:
    std::wstring m_value = L"—";
};

class CXmrthTrafficPlugin : public ITMPlugin
{
public:
    IPluginItem* GetItem(int index) override { return index == 0 ? &m_item : nullptr; }

    void DataRequired() override
    {
        Usage u;
        bool from_cache = false;
        std::wstring updated, error;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            u = g_snapshot.usage;
            from_cache = g_snapshot.from_cache;
            updated = g_snapshot.updated;
            error = g_snapshot.error;
        }

        if (u.ok)
        {
            unsigned long long used = u.upload + u.download;
            unsigned long long remain = u.total > used ? u.total - used : 0;
            m_item.Set(FormatGB(remain));

            m_tooltip = L"VPN 流量：剩余 " + FormatGB(remain)
                + L" / 共 " + FormatGB(u.total)
                + L"\n已用 " + FormatGB(used)
                + L"，到期 " + FormatDateTime(u.expire)
                + L"\n数据" + (from_cache ? L"来自 Clash Verge 缓存（" : L"刚刚获取（")
                + updated + L"）";
        }
        else
        {
            m_item.Set(L"读取失败");
            m_tooltip = L"VPN 流量：" + (error.empty() ? std::wstring(L"尚未获取") : error);
        }
    }

    const wchar_t* GetInfo(PluginInfoIndex index) override
    {
        switch (index)
        {
        case TMI_NAME:        return L"VPN 剩余流量";
        case TMI_DESCRIPTION: return L"自动读取 Clash Verge 的订阅链接和流量信息";
        case TMI_AUTHOR:      return L"DeepSeek Harness";
        case TMI_COPYRIGHT:   return L"";
        case TMI_VERSION:     return L"1.1";
        case TMI_URL:         return L"";
        default:              return L"";
        }
    }

    const wchar_t* GetTooltipInfo() override { return m_tooltip.c_str(); }

    void Start()
    {
        if (g_started.exchange(true)) return;
        g_stop.store(false);
        g_worker = std::thread(WorkerLoop);
        g_worker.detach();
    }

private:
    CItem m_item;
    std::wstring m_tooltip = L"正在读取…";
};

static CXmrthTrafficPlugin g_plugin;

extern "C" __declspec(dllexport) ITMPlugin* TMPluginGetInstance()
{
    g_plugin.Start();
    return &g_plugin;
}

BOOL APIENTRY DllMain(HMODULE, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_DETACH)
        g_stop.store(true);
    return TRUE;
}
