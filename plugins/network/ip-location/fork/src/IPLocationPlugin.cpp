#include "IPLocationPlugin.h"
#include "NetworkHelper.h"

#include <windows.h>
#include <array>
#include <chrono>
#include <cstdio>
#include <future>
#include <regex>

namespace
{
constexpr auto kRefreshInterval = std::chrono::seconds(30);
constexpr auto kRetryInterval = std::chrono::seconds(10);
constexpr int kProbeTimeoutMs = 3000;
constexpr int kGeoTimeoutMs = 5000;

struct IPSource
{
    const wchar_t* url;
    const wchar_t* name;
};

constexpr std::array<IPSource, 5> kIPSources{{
    { L"https://ipv4.icanhazip.com/", L"icanhazip.com" },
    { L"https://api4.ipify.org/", L"ipify.org" },
    { L"https://v4.ident.me/", L"ident.me" },
    { L"https://ipinfo.io/ip", L"ipinfo.io" },
    { L"https://api.ip.sb/ip", L"ip.sb" },
}};

std::wstring Trim(const std::wstring& value)
{
    const wchar_t* whitespace = L" \t\n\r\f\v";
    const size_t first = value.find_first_not_of(whitespace);
    if (first == std::wstring::npos)
        return {};
    const size_t last = value.find_last_not_of(whitespace);
    return value.substr(first, last - first + 1);
}

bool IsIPv4(const std::wstring& ip)
{
    int parts = 0;
    int digits = 0;
    int value = 0;
    for (size_t i = 0; i <= ip.size(); ++i)
    {
        const wchar_t c = i == ip.size() ? L'.' : ip[i];
        if (c >= L'0' && c <= L'9')
        {
            if (++digits > 3)
                return false;
            value = value * 10 + (c - L'0');
            if (value > 255)
                return false;
        }
        else if (c == L'.')
        {
            if (digits == 0)
                return false;
            ++parts;
            digits = 0;
            value = 0;
        }
        else
        {
            return false;
        }
    }
    return parts == 4;
}

std::wstring JsonString(const std::string& json, const std::string& key)
{
    try
    {
        const std::regex pattern("\"" + key + "\"\\s*:\\s*\"([^\"]*)\"");
        std::smatch match;
        if (std::regex_search(json, match, pattern) && match.size() > 1)
            return Trim(NetworkHelper::Utf8ToWString(match[1].str()));
    }
    catch (...) {}
    return {};
}

std::wstring CacheBustedUrl(const std::wstring& url)
{
    static std::atomic<unsigned long> counter{ 0 };
    const unsigned long long nonce = (GetTickCount64() << 16) ^ ++counter;
    return url + (url.find(L'?') == std::wstring::npos ? L"?" : L"&") +
        L"_=" + std::to_wstring(nonce);
}

HttpResponse Fetch(const std::wstring& url, int timeoutMs)
{
    return NetworkHelper::HttpGet(CacheBustedUrl(url), timeoutMs);
}

std::wstring CurrentTimeText()
{
    SYSTEMTIME time{};
    GetLocalTime(&time);
    wchar_t buffer[16]{};
#ifdef _MSC_VER
    swprintf_s(buffer, L"%02d:%02d:%02d", time.wHour, time.wMinute, time.wSecond);
#else
    swprintf(buffer, 16, L"%02d:%02d:%02d", time.wHour, time.wMinute, time.wSecond);
#endif
    return buffer;
}
}

CIPLocationPlugin& CIPLocationPlugin::Instance()
{
    // 故意泄漏：这个对象持有后台轮询线程，绝不能在 DLL 卸载（DllMain 持加载器锁）时析构，
    // 否则 join 线程会和 DLL_THREAD_DETACH 互相等锁而死锁。进程退出时由系统回收。
    static CIPLocationPlugin* instance = new CIPLocationPlugin();
    return *instance;
}

CIPLocationPlugin::CIPLocationPlugin()
    : m_name(L"IP Location"),
      m_description(L"显示当前公网 IPv4 与归属地，可右键「立即刷新 IP」"),
      m_author(L"byLennert"),
      m_version(L"1.1.0-dsh1"),
      m_url(L"https://github.com/byLennert/IPLocation_for_TrafficMonitor")
{
    StartUpdateThread();
}

CIPLocationPlugin::~CIPLocationPlugin()
{
    m_stopThread = true;
    m_wakeCv.notify_all();
    if (m_updateThread.joinable())
        m_updateThread.join();
}

void* CIPLocationPlugin::GetPluginIcon()
{
    return nullptr;
}

IPluginItem* CIPLocationPlugin::GetItem(int index)
{
    return index == 0 ? &m_item : nullptr;
}

void CIPLocationPlugin::DataRequired()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_newDataReady)
        return;

    if (m_nextIP.empty())
    {
        const std::wstring status = m_nextStatus.empty() ? L"Failed" : m_nextStatus;
        m_item.SetStatus(status);
        m_tooltip = status;
        if (!m_lastGoodIP.empty())
            m_tooltip += L"\r\n上次成功: " + m_lastGoodTimeText + L" (" + m_lastGoodIP + L")";
        m_tooltip += L"\r\n检查时间: " + m_nextTimeText;
    }
    else
    {
        m_item.SetIPInfo(m_nextIP, m_nextCountry);
        m_lastGoodIP = m_nextIP;
        m_lastGoodTimeText = m_nextTimeText;
        m_tooltip = L"Public IP: " + m_nextIP;
        if (!m_nextCountry.empty())
            m_tooltip += L"\r\n国家: " + m_nextCountry;

        const std::wstring location = !m_nextCity.empty() ? m_nextCity :
            (!m_nextRegion.empty() ? m_nextRegion : m_nextCountry);
        if (!location.empty())
            m_tooltip += L"\r\n地区: " + location;
        m_tooltip += L"\r\n更新时间: " + m_nextTimeText;
        if (!m_nextSource.empty())
            m_tooltip += L"\r\n数据源: " + m_nextSource;
    }
    m_newDataReady = false;
}

const wchar_t* CIPLocationPlugin::GetInfo(PluginInfoIndex index)
{
    switch (index)
    {
    case TMI_NAME: return m_name.c_str();
    case TMI_DESCRIPTION: return m_description.c_str();
    case TMI_AUTHOR: return m_author.c_str();
    case TMI_COPYRIGHT: return m_copyright.c_str();
    case TMI_VERSION: return m_version.c_str();
    case TMI_URL: return m_url.c_str();
    default: return L"";
    }
}

const wchar_t* CIPLocationPlugin::GetTooltipInfo()
{
    thread_local std::wstring snapshot;
    std::lock_guard<std::mutex> lock(m_mutex);
    snapshot = m_tooltip;
    return snapshot.c_str();
}

void CIPLocationPlugin::StartUpdateThread()
{
    m_updateThread = std::thread([this]() {
        bool succeeded = UpdateData();
        while (!m_stopThread)
        {
            std::unique_lock<std::mutex> lock(m_wakeMutex);
            m_wakeCv.wait_for(lock, succeeded ? kRefreshInterval : kRetryInterval,
                [this]() { return m_stopThread || m_forceUpdate; });
            if (m_stopThread)
                return;
            m_forceUpdate = false;
            lock.unlock();
            succeeded = UpdateData();
        }
    });
}

void CIPLocationPlugin::ForceUpdate()
{
    {
        std::lock_guard<std::mutex> lock(m_wakeMutex);
        m_forceUpdate = true;
    }
    m_wakeCv.notify_one();
}

int CIPLocationPlugin::GetCommandCount()
{
    return 1;
}

const wchar_t* CIPLocationPlugin::GetCommandName(int command_index)
{
    return command_index == 0 ? L"立即刷新 IP" : nullptr;
}

void* CIPLocationPlugin::GetCommandIcon(int command_index)
{
    (void)command_index;
    return nullptr;
}

void CIPLocationPlugin::OnPluginCommand(int command_index, void* hWnd, void* para)
{
    (void)hWnd;
    (void)para;
    if (command_index != 0)
        return;

    m_manualPending = true;
    ForceUpdate();
    // 立刻给一点可见反馈：完成前提示里先挂一行“刷新中”，
    // 等新数据到达时 DataRequired 会整段重建提示。
    std::lock_guard<std::mutex> lock(m_mutex);
    m_tooltip += L"\r\n手动刷新中…";
}

void CIPLocationPlugin::OnExtenedInfo(ExtendedInfoIndex index, const wchar_t* data)
{
    if (index == ITMPlugin::EI_CONFIG_DIR)
        m_configDir = (data != nullptr) ? data : L"";
}

// 每次查询写一行日志：时间,触发方式,IP,国家/地区,数据源
void CIPLocationPlugin::AppendSampleLog(const std::wstring& ip, const std::wstring& country,
    const std::wstring& sourceNote, bool manual)
{
    if (m_configDir.empty())
        return;
    const std::wstring path = m_configDir + L"IPLocationPlugin.log";
    HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ,
                              nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return;

    // 统一转成 UTF-8，避免中文在 %ls 转换时被截断
    auto utf8 = [](const std::wstring& text) -> std::string {
        if (text.empty())
            return std::string("-");
        const int need = WideCharToMultiByte(CP_UTF8, 0, text.c_str(),
            static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
        if (need <= 0)
            return std::string("-");
        std::string out(static_cast<size_t>(need), '\0');
        WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
            &out[0], need, nullptr, nullptr);
        return out;
    };

    SYSTEMTIME st{};
    GetLocalTime(&st);
    char line[512] = {};
    const int len = snprintf(line, sizeof(line),
        "%04d-%02d-%02d %02d:%02d:%02d,%s,%s,%s,%s\r\n",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
        manual ? "manual" : "auto",
        utf8(ip).c_str(), utf8(country).c_str(), utf8(sourceNote).c_str());
    if (len > 0)
    {
        DWORD written = 0;
        WriteFile(file, line, static_cast<DWORD>(len), &written, nullptr);
    }
    CloseHandle(file);
}

std::wstring CIPLocationPlugin::FetchPublicIP(std::wstring& sourceNote)
{
    constexpr size_t batchSize = 3;
    std::array<std::wstring, batchSize> answers;
    std::array<std::future<std::wstring>, batchSize> requests;
    const size_t rotation = m_sourceRotation;

    for (size_t i = 0; i < batchSize; ++i)
    {
        const IPSource source = kIPSources[(rotation + i) % kIPSources.size()];
        requests[i] = std::async(std::launch::async, [source]() -> std::wstring {
            try
            {
                const HttpResponse response = Fetch(source.url, kProbeTimeoutMs);
                if (!response.Ok())
                    return {};
                const std::wstring candidate = Trim(NetworkHelper::Utf8ToWString(response.body));
                if (IsIPv4(candidate))
                    return candidate;
            }
            catch (...) {}
            return {};
        });
    }
    for (size_t i = 0; i < batchSize; ++i)
        answers[i] = requests[i].get();
    m_sourceRotation = (rotation + 1) % kIPSources.size();

    std::wstring best;
    size_t bestVotes = 0;
    size_t bestIndex = 0;
    size_t validAnswers = 0;
    for (const std::wstring& answer : answers)
        if (!answer.empty())
            ++validAnswers;

    for (size_t i = 0; i < batchSize; ++i)
    {
        if (answers[i].empty())
            continue;
        size_t votes = 0;
        for (const std::wstring& answer : answers)
            if (answer == answers[i])
                ++votes;
        if (votes > bestVotes)
        {
            best = answers[i];
            bestVotes = votes;
            bestIndex = i;
        }
    }

    if (!best.empty())
    {
        sourceNote = std::wstring(kIPSources[(rotation + bestIndex) % kIPSources.size()].name) +
            L" (" + std::to_wstring(bestVotes) + L"/" + std::to_wstring(validAnswers) + L" 一致)";
        return best;
    }

    // A JSON source is a last resort when the three plain-text services all fail.
    const HttpResponse fallback = Fetch(L"https://ipwho.is/", kProbeTimeoutMs);
    if (fallback.Ok())
    {
        const std::wstring candidate = JsonString(fallback.body, "ip");
        if (IsIPv4(candidate))
        {
            sourceNote = L"ipwho.is";
            return candidate;
        }
    }
    return {};
}

bool CIPLocationPlugin::FetchGeo(const std::wstring& ip)
{
    std::wstring country;
    std::wstring region;
    std::wstring city;

    const HttpResponse who = Fetch(L"https://ipwho.is/" + ip + L"?lang=zh-CN", kGeoTimeoutMs);
    if (who.Ok())
    {
        country = JsonString(who.body, "country");
        region = JsonString(who.body, "region");
        city = JsonString(who.body, "city");
    }

    // ip-api.com's free endpoint is HTTP only; use it solely as a geo fallback.
    if (country.empty() && !m_stopThread)
    {
        const HttpResponse geo = Fetch(L"http://ip-api.com/json/" + ip +
            L"?fields=status,country,regionName,city&lang=zh-CN", kGeoTimeoutMs);
        if (geo.Ok() && JsonString(geo.body, "status") == L"success")
        {
            country = JsonString(geo.body, "country");
            region = JsonString(geo.body, "regionName");
            city = JsonString(geo.body, "city");
        }
    }

    if (country.empty())
        return false;
    m_geoIP = ip;
    m_geoCountry = country;
    m_geoRegion = region;
    m_geoCity = city;
    return true;
}

void CIPLocationPlugin::Publish(const std::wstring& ip, const std::wstring& status,
    const std::wstring& sourceNote, const std::wstring& checkedAt)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const bool cachedGeo = !ip.empty() && ip == m_geoIP;
    m_nextIP = ip;
    m_nextCountry = cachedGeo ? m_geoCountry : L"";
    m_nextRegion = cachedGeo ? m_geoRegion : L"";
    m_nextCity = cachedGeo ? m_geoCity : L"";
    m_nextStatus = status;
    m_nextSource = sourceNote;
    m_nextTimeText = checkedAt;
    m_newDataReady = true;
}

bool CIPLocationPlugin::UpdateData()
{
    const bool manual = m_manualPending.exchange(false);
    std::wstring ip;
    std::wstring sourceNote;
    try { ip = FetchPublicIP(sourceNote); }
    catch (...) { ip.clear(); }
    const std::wstring checkedAt = CurrentTimeText();

    if (m_stopThread)
        return false;
    if (ip.empty())
    {
        Publish(L"", L"Failed", L"", checkedAt);
        AppendSampleLog(L"", L"", sourceNote, manual);
        return false;
    }

    // Publish the new address before the slower location lookup completes.
    Publish(ip, L"", sourceNote, checkedAt);
    if (ip != m_geoIP && !m_stopThread)
    {
        bool found = false;
        try { found = FetchGeo(ip); }
        catch (...) {}
        if (found && !m_stopThread)
            Publish(ip, L"", sourceNote, checkedAt);
    }
    AppendSampleLog(ip, m_geoCountry, sourceNote, manual);
    return true;
}

extern "C" __declspec(dllexport) ITMPlugin* TMPluginGetInstance()
{
    return &CIPLocationPlugin::Instance();
}

// 把本模块钉在进程地址空间里：TrafficMonitor 退出时 FreeLibrary 不会真正卸载，
// 后台线程也就不存在“代码被卸载后还在跑”的窗口。配合上面泄漏的单例，
// 退出路径上没有 join、没有静态析构，卸载是 0ms 且不会卡住主程序。
BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hinst);
        HMODULE pinned = nullptr;
        GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
            reinterpret_cast<LPCWSTR>(&DllMain), &pinned);
    }
    return TRUE;
}
