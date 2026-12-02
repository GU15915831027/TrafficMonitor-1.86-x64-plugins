// LinkSpeedPlugin.cpp
// TrafficMonitor 1.86 (x64) 插件：在任务栏窗口显示“聚合链路速率”
//
// 每隔 N 分钟（默认 1 分钟）枚举一次本机网卡，把所有已连接网卡的
// 协商链路速率相加，作为一个新的显示项目交给 TrafficMonitor 绘制。
// 改 LinkSpeedPlugin.ini 后会自动重载，无需重启 TrafficMonitor。
//
// 纯 Win32 API 实现，不依赖 MFC / ATL，也不依赖 TrafficMonitor 的导入库。

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define _WIN32_WINNT 0x0601

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <cwctype>
#include <cstdio>
#include <string>
#include <vector>

#include "PluginInterface.h"

#pragma comment(lib, "iphlpapi.lib")

namespace {

const wchar_t* const kVirtualHints[] = {
    L"virtual",   L"hyper-v",   L"vethernet",  L"vmware",
    L"virtualbox", L"tap-windows", L"tap adapter", L"wan miniport",
    L"bluetooth", L"pseudo",    L"teredo",     L"isatap",
    L"6to4",      L"vpn",       L"anyconnect", L"openvpn",
    L"wireguard", L"tailscale", L"zerotier",   L"clash",
    L"npcap",     L"wintun",    L"wsl",        L"docker",
    L"hamachi",   L"radmin",    L"sangfor",    L"easyconnect",
};

struct NicSnapshot
{
    std::wstring name;
    std::wstring desc;
    unsigned long long speed_bps = 0;
    unsigned int if_type = 0;
    bool up = false;
    bool virtual_nic = false;
    bool included = false;
};

struct PluginState
{
    std::wstring agg_text = L"0 bps";
    std::wstring links_text = L"0";
    std::wstring tooltip;
    std::wstring config_dir;
    std::wstring ini_path;
    FILETIME ini_mtime = {};
    bool ini_mtime_valid = false;
    int interval_minutes = 1;
    bool include_virtual = false;
    bool log_samples = true;
    unsigned long long last_tick = 0;
    SYSTEMTIME last_time = {};
    std::vector<NicSnapshot> nics;
};

PluginState g_state;

std::wstring ToLower(std::wstring value)
{
    for (size_t i = 0; i < value.size(); ++i)
        value[i] = static_cast<wchar_t>(towlower(value[i]));
    return value;
}

// 1 Gbps / 2.5 Gbps / 100 Mbps / 10 Kbps
std::wstring FormatSpeed(unsigned long long bps)
{
    wchar_t buf[64] = {};
    if (bps == 0)
        return L"0 bps";
    if (bps >= 1000000000ULL)
    {
        double gbps = static_cast<double>(bps) / 1.0e9;
        double rounded = static_cast<double>(static_cast<long long>(gbps * 100.0 + 0.5)) / 100.0;
        if (rounded == static_cast<long long>(rounded))
            swprintf(buf, 64, L"%.0f Gbps", rounded);
        else if (rounded * 10.0 == static_cast<long long>(rounded * 10.0))
            swprintf(buf, 64, L"%.1f Gbps", rounded);
        else
            swprintf(buf, 64, L"%.2f Gbps", rounded);
    }
    else if (bps >= 1000000ULL)
    {
        double mbps = static_cast<double>(bps) / 1.0e6;
        swprintf(buf, 64, L"%.0f Mbps", mbps);
    }
    else if (bps >= 1000ULL)
    {
        swprintf(buf, 64, L"%.0f Kbps", static_cast<double>(bps) / 1000.0);
    }
    else
    {
        swprintf(buf, 64, L"%llu bps", bps);
    }
    return std::wstring(buf);
}

bool IsVirtualNic(const std::wstring& name, const std::wstring& desc, unsigned int if_type)
{
    if (if_type == IF_TYPE_SOFTWARE_LOOPBACK || if_type == IF_TYPE_TUNNEL)
        return true;
    std::wstring text = ToLower(desc + L" " + name);
    for (size_t i = 0; i < sizeof(kVirtualHints) / sizeof(kVirtualHints[0]); ++i)
    {
        if (text.find(kVirtualHints[i]) != std::wstring::npos)
            return true;
    }
    return false;
}

bool EnumerateNics(std::vector<NicSnapshot>& out)
{
    out.clear();

    ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG size = 16 * 1024;
    std::vector<BYTE> buffer(size);
    ULONG ret = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr,
                                     reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
    if (ret == ERROR_BUFFER_OVERFLOW)
    {
        buffer.resize(size);
        ret = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr,
                                   reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
    }
    if (ret != NO_ERROR)
        return false;

    for (IP_ADAPTER_ADDRESSES* p = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
         p != nullptr; p = p->Next)
    {
        NicSnapshot nic;
        if (p->FriendlyName != nullptr)
            nic.name = p->FriendlyName;
        if (p->Description != nullptr)
            nic.desc = p->Description;
        nic.if_type = p->IfType;
        nic.up = (p->OperStatus == IfOperStatusUp);
        nic.speed_bps = (p->TransmitLinkSpeed > p->ReceiveLinkSpeed)
                            ? p->TransmitLinkSpeed
                            : p->ReceiveLinkSpeed;
        nic.virtual_nic = IsVirtualNic(nic.name, nic.desc, nic.if_type);
        nic.included = nic.up && nic.speed_bps > 0 && !nic.virtual_nic;
        out.push_back(nic);
    }
    return true;
}

void AppendSampleLog(unsigned long long total_bps, int link_count)
{
    if (!g_state.log_samples || g_state.config_dir.empty())
        return;
    std::wstring path = g_state.config_dir + L"LinkSpeedPlugin.log";
    HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ,
                              nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    char line[256] = {};
    int len = snprintf(line, sizeof(line), "%04d-%02d-%02d %02d:%02d:%02d,%llu,%d\r\n",
                       st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                       total_bps, link_count);
    if (len > 0)
    {
        DWORD written = 0;
        WriteFile(file, line, static_cast<DWORD>(len), &written, nullptr);
    }
    CloseHandle(file);
}

void SampleNow()
{
    std::vector<NicSnapshot> nics;
    EnumerateNics(nics);

    unsigned long long total = 0;
    int count = 0;
    for (size_t i = 0; i < nics.size(); ++i)
    {
        NicSnapshot& nic = nics[i];
        if (nic.virtual_nic && g_state.include_virtual && nic.up && nic.speed_bps > 0)
            nic.included = true;
        if (!nic.included)
            continue;
        total += nic.speed_bps;
        ++count;
    }

    g_state.nics.swap(nics);
    g_state.agg_text = FormatSpeed(total);
    g_state.links_text = std::to_wstring(count);
    GetLocalTime(&g_state.last_time);
    g_state.last_tick = GetTickCount64();

    std::wstring tip = L"聚合链路速率: " + g_state.agg_text;
    tip += L"（" + std::to_wstring(count) + L" 条链路）\n";
    bool any_line = false;
    for (size_t i = 0; i < g_state.nics.size(); ++i)
    {
        const NicSnapshot& nic = g_state.nics[i];
        if (!nic.included)
            continue;
        tip += nic.name + L": " + FormatSpeed(nic.speed_bps) + L"\n";
        any_line = true;
    }
    if (!any_line)
        tip += L"当前没有已连接的网卡\n";

    wchar_t stamp[64] = {};
    swprintf(stamp, 64, L"%02d:%02d", g_state.last_time.wHour, g_state.last_time.wMinute);
    tip += L"采样时间: ";
    tip += stamp;
    tip += L"　刷新间隔: " + std::to_wstring(g_state.interval_minutes) + L" 分钟";
    g_state.tooltip = tip;

    AppendSampleLog(total, count);
}

// 传值参数：允许用 g_state.config_dir 自己重新加载（自动重载配置时用）。
void LoadConfig(const std::wstring& dir)
{
    g_state.config_dir = dir;
    if (g_state.config_dir.empty())
        return;

    std::wstring path = g_state.config_dir + L"LinkSpeedPlugin.ini";
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
    {
        WritePrivateProfileStringW(L"settings", L"interval_minutes", L"1", path.c_str());
        WritePrivateProfileStringW(L"settings", L"include_virtual", L"0", path.c_str());
        WritePrivateProfileStringW(L"settings", L"log_samples", L"1", path.c_str());
    }

    int interval = static_cast<int>(GetPrivateProfileIntW(L"settings", L"interval_minutes", 1, path.c_str()));
    if (interval < 1)
        interval = 1;
    if (interval > 1440)
        interval = 1440;
    g_state.interval_minutes = interval;
    g_state.include_virtual = GetPrivateProfileIntW(L"settings", L"include_virtual", 0, path.c_str()) != 0;
    g_state.log_samples = GetPrivateProfileIntW(L"settings", L"log_samples", 1, path.c_str()) != 0;

    // 记住 ini 的修改时间，供 ConfigChanged() 判断要不要自动重载。
    g_state.ini_path = path;
    WIN32_FILE_ATTRIBUTE_DATA attr = {};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attr))
    {
        g_state.ini_mtime = attr.ftLastWriteTime;
        g_state.ini_mtime_valid = true;
    }
    else
    {
        g_state.ini_mtime_valid = false;
    }
}

// ini 被改过就返回 true（并且刷新记录的时间戳）。
// 这样改 interval_minutes 之类不用重启 TrafficMonitor。
bool ConfigChanged()
{
    if (g_state.ini_path.empty())
        return false;
    WIN32_FILE_ATTRIBUTE_DATA attr = {};
    if (!GetFileAttributesExW(g_state.ini_path.c_str(), GetFileExInfoStandard, &attr))
        return false;
    if (!g_state.ini_mtime_valid ||
        CompareFileTime(&attr.ftLastWriteTime, &g_state.ini_mtime) != 0)
    {
        g_state.ini_mtime = attr.ftLastWriteTime;
        g_state.ini_mtime_valid = true;
        return true;
    }
    return false;
}

//////////////////////////////////////////////////////////////////////////
// 显示项目：聚合链路速率
class CLinkSpeedItem : public IPluginItem
{
public:
    const wchar_t* GetItemName() const override { return L"聚合链路速率"; }
    const wchar_t* GetItemId() const override { return L"link_speed_aggregate"; }
    const wchar_t* GetItemLableText() const override { return L"链路: "; }
    const wchar_t* GetItemValueText() const override { return g_state.agg_text.c_str(); }
    const wchar_t* GetItemValueSampleText() const override { return L"10.0 Gbps"; }
};

//////////////////////////////////////////////////////////////////////////
// 显示项目：参与聚合的链路数量
class CLinkCountItem : public IPluginItem
{
public:
    const wchar_t* GetItemName() const override { return L"聚合链路数"; }
    const wchar_t* GetItemId() const override { return L"link_speed_count"; }
    const wchar_t* GetItemLableText() const override { return L"链路数: "; }
    const wchar_t* GetItemValueText() const override { return g_state.links_text.c_str(); }
    const wchar_t* GetItemValueSampleText() const override { return L"9"; }
};

//////////////////////////////////////////////////////////////////////////
// 插件对象
class CLinkSpeedPlugin : public ITMPlugin
{
public:
    IPluginItem* GetItem(int index) override
    {
        switch (index)
        {
        case 0:
            return &m_speed_item;
        case 1:
            return &m_count_item;
        default:
            return nullptr;
        }
    }

    void DataRequired() override
    {
        // ini 改过就当场重载，不用重启 TrafficMonitor。
        if (ConfigChanged())
            LoadConfig(g_state.config_dir);

        const unsigned long long now = GetTickCount64();
        const unsigned long long interval = static_cast<unsigned long long>(g_state.interval_minutes) * 60000ULL;
        if (g_state.last_tick == 0 || now < g_state.last_tick || now - g_state.last_tick >= interval)
            SampleNow();
    }

    const wchar_t* GetInfo(PluginInfoIndex index) override
    {
        switch (index)
        {
        case TMI_NAME:
            return L"聚合链路速率";
        case TMI_DESCRIPTION:
            return L"显示本机所有已连接网卡的协商链路速率之和（默认每 1 分钟采样一次）";
        case TMI_AUTHOR:
            return L"DSH";
        case TMI_COPYRIGHT:
            return L"MIT License";
        case TMI_VERSION:
            return L"1.0.0";
        case TMI_URL:
            return L"https://github.com/zhongyang219/TrafficMonitor";
        default:
            return L"";
        }
    }

    const wchar_t* GetTooltipInfo() override { return g_state.tooltip.c_str(); }

    void OnExtenedInfo(ExtendedInfoIndex index, const wchar_t* data) override
    {
        if (index == ITMPlugin::EI_CONFIG_DIR)
            LoadConfig(data != nullptr ? std::wstring(data) : std::wstring());
    }

    int GetCommandCount() override { return 1; }

    const wchar_t* GetCommandName(int command_index) override
    {
        return (command_index == 0) ? L"立即刷新聚合链路" : nullptr;
    }

    void OnPluginCommand(int command_index, void* hWnd, void* para) override
    {
        if (command_index == 0)
            SampleNow();
    }

private:
    CLinkSpeedItem m_speed_item;
    CLinkCountItem m_count_item;
};

CLinkSpeedPlugin g_plugin;

} // namespace

extern "C" __declspec(dllexport) ITMPlugin* TMPluginGetInstance()
{
    return &g_plugin;
}
