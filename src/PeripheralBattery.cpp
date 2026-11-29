// TrafficMonitor 插件：外设电量
//  · 维咖 NUT65 CU 键盘：蓝牙模式下读 Windows 设备属性 DEVPKEY_Device_BatteryLevel
//    （键盘 BLE 固件实现的 GATT Battery Service 0x180F）
//  · Logitech G Pro Wireless：经 Lightspeed 接收器走 HID++ 2.0
//    feature 0x1000 取百分比；不支持时退到 0x1001 电压并按锂电曲线换算
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <setupapi.h>
#include <hidsdi.h>
#include <string>
#include <vector>
#include <atomic>
#include <mutex>
#include <thread>
#include <chrono>
#include "PluginInterface.h"

static const GUID kHidInterfaceGuid =
{ 0x4D1E55B2, 0xF16F, 0x11CF, { 0x88, 0xCB, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30 } };

static const DEVPROPKEY kBatteryLevelKey =
{ { 0x104ea319, 0x6ee2, 0x4701, { 0xbd, 0x47, 0x8d, 0xdb, 0xf4, 0x25, 0xbb, 0xe5 } }, 2 };

static const wchar_t* kKeyboardKeyword = L"NUT65";

//////////////////////////////////////////////////////////////////////////
// 日志（写在插件 DLL 同目录，仅状态变化时追加）

static void AppendLog(const std::wstring& msg)
{
    static std::wstring log_path;
    static bool inited = false;
    if (!inited)
    {
        inited = true;
        wchar_t path[MAX_PATH] = {};
        HMODULE mod = nullptr;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            (LPCWSTR)&AppendLog, &mod) && GetModuleFileNameW(mod, path, MAX_PATH))
        {
            std::wstring p(path);
            size_t pos = p.find_last_of(L"\\/");
            if (pos != std::wstring::npos) p = p.substr(0, pos + 1);
            log_path = p + L"PeripheralBattery.log";
        }
    }
    if (log_path.empty()) return;

    int len = WideCharToMultiByte(CP_UTF8, 0, msg.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return;
    std::string utf8(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, msg.c_str(), -1, &utf8[0], len, nullptr, nullptr);

    HANDLE f = CreateFileW(log_path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr,
        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD wrote = 0;
    WriteFile(f, utf8.c_str(), (DWORD)strlen(utf8.c_str()), &wrote, nullptr);
    WriteFile(f, "\r\n", 2, &wrote, nullptr);
    CloseHandle(f);
}

//////////////////////////////////////////////////////////////////////////
// 键盘：Windows 蓝牙设备属性

static int DecodePropLevel(DWORD type, const BYTE* buf)
{
    switch (type)
    {
    case DEVPROP_TYPE_BYTE:   return buf[0];
    case DEVPROP_TYPE_INT16:  return *(const SHORT*)buf;
    case DEVPROP_TYPE_UINT16: return *(const USHORT*)buf;
    case DEVPROP_TYPE_INT32:  return *(const LONG*)buf;
    case DEVPROP_TYPE_UINT32: return (int)*(const ULONG*)buf;
    case DEVPROP_TYPE_UINT64: return (int)*(const ULONGLONG*)buf;
    default: return -1;
    }
}

static int QueryKeyboard()
{
    HDEVINFO set = SetupDiGetClassDevsW(nullptr, nullptr, nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES);
    if (set == INVALID_HANDLE_VALUE) return -1;

    int level = -1;
    SP_DEVINFO_DATA info = {};
    info.cbSize = sizeof(info);
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &info); ++i)
    {
        wchar_t name[512] = {};
        DWORD type = 0, need = 0;
        if (!SetupDiGetDeviceRegistryPropertyW(set, &info, SPDRP_FRIENDLYNAME, &type, (PBYTE)name, sizeof(name), &need))
            continue;
        if (std::wstring(name).find(kKeyboardKeyword) == std::wstring::npos)
            continue;

        BYTE buf[32] = {};
        DWORD ptype = 0, req = 0;
        if (!SetupDiGetDevicePropertyW(set, &info, &kBatteryLevelKey, &ptype, buf, sizeof(buf), &req, 0))
            continue;

        int lvl = DecodePropLevel(ptype, buf);
        if (lvl >= 0 && lvl <= 100) { level = lvl; break; }
    }
    SetupDiDestroyDeviceInfoList(set);
    return level;
}

//////////////////////////////////////////////////////////////////////////
// Logitech HID++ 2.0（20 字节长报文，report id 0x11）

struct HidDev
{
    HANDLE h = INVALID_HANDLE_VALUE;
    ~HidDev() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
};

static bool IoSync(HANDLE h, bool write, BYTE* buf, DWORD len, DWORD timeoutMs, DWORD* done)
{
    OVERLAPPED ov = {};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ov.hEvent) return false;
    BOOL ok = write ? WriteFile(h, buf, len, done, &ov) : ReadFile(h, buf, len, done, &ov);
    if (!ok && GetLastError() == ERROR_IO_PENDING)
    {
        if (WaitForSingleObject(ov.hEvent, timeoutMs) == WAIT_OBJECT_0)
            ok = GetOverlappedResult(h, &ov, done, FALSE);
        else
        {
            // 取消后必须等到操作真正结束，否则栈上的 OVERLAPPED/buffer 会在
            // 内核仍持有指针时失效
            CancelIo(h);
            DWORD dummy = 0;
            GetOverlappedResult(h, &ov, &dummy, TRUE);
            ok = FALSE;
        }
    }
    CloseHandle(ov.hEvent);
    return ok != FALSE;
}

// 返回 16 表示成功（payload 16 字节），-1 超时，-2 HID++ 错误帧，-3 I/O 错误
static int LogiTransact(HANDLE h, BYTE dev, BYTE feat, BYTE func, const BYTE* params, int plen, BYTE* payload)
{
    BYTE req[20] = {};
    req[0] = 0x11;
    req[1] = dev;
    req[2] = feat;
    req[3] = (BYTE)((func & 0xF0) | 0x08);
    if (params && plen > 0) memcpy(req + 4, params, (size_t)(plen > 16 ? 16 : plen));

    DWORD wrote = 0;
    if (!IoSync(h, true, req, 20, 500, &wrote)) return -3;

    ULONGLONG deadline = GetTickCount64() + 600;
    while (GetTickCount64() < deadline)
    {
        BYTE buf[20] = {};
        DWORD rd = 0;
        if (!IoSync(h, false, buf, 20, 120, &rd)) continue;
        if (rd != 20 || buf[0] != 0x11) continue;
        if (buf[1] != dev && buf[1] != (BYTE)(dev ^ 0xFF)) continue;
        if (buf[2] == 0x8F || buf[2] == 0xFF) return -2;
        if (buf[2] == feat && (buf[3] & 0x0F) == 0x08)
        {
            memcpy(payload, buf + 4, 16);
            return 16;
        }
    }
    return -1;
}

static int LogiFeature(HANDLE h, BYTE dev, int feature)
{
    BYTE params[3] = { (BYTE)(feature >> 8), (BYTE)feature, 0 };
    BYTE payload[16] = {};
    int n = LogiTransact(h, dev, 0, 0, params, 3, payload);
    return n < 0 ? n : payload[0];
}

// 锂电放电曲线（mV -> %），仅用于只报电压的型号
static int VoltageToPercent(int mv)
{
    struct Point { int mv, pct; };
    static const Point table[] = {
        {4200,100},{4150,97},{4100,93},{4050,88},{4000,82},{3950,74},{3900,65},
        {3850,55},{3800,45},{3750,35},{3700,26},{3650,17},{3600,9},{3550,4},{3500,1},{3400,0}
    };
    const int n = (int)(sizeof(table) / sizeof(table[0]));
    if (mv >= table[0].mv) return 100;
    if (mv <= table[n - 1].mv) return 0;
    for (int i = 0; i + 1 < n; ++i)
    {
        if (mv <= table[i].mv && mv >= table[i + 1].mv)
        {
            const int span = table[i].mv - table[i + 1].mv;
            const int diff = table[i].pct - table[i + 1].pct;
            return table[i + 1].pct + (mv - table[i + 1].mv) * diff / span;
        }
    }
    return -1;
}

class LogitechMouse
{
public:
    struct Result
    {
        int level = -1;
        int millivolts = 0;
        bool charging = false;
        bool stale = false;
    };

    Result Poll()
    {
        Result r = PollOnce();
        if (r.level < 0)
        {
            // 鼠标在两次轮询之间会休眠，第一包常常超时；稍等再问一次就会回
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            r = PollOnce();
        }

        if (r.level >= 0)
        {
            m_lastLevel = r.level;
            m_lastMv = r.millivolts;
            m_lastOk = GetTickCount64();
            r.stale = false;
        }
        else if (m_lastLevel >= 0 && GetTickCount64() - m_lastOk < 86400000ULL)
        {
            // 5 分钟内的最近读数仍然可用，避免任务栏在 77% 和未连接之间闪
            r.level = m_lastLevel;
            r.millivolts = m_lastMv;
            r.stale = true;
        }
        return r;
    }

private:
    Result PollOnce()
    {
        Result r;
        if (!EnsureOpen()) return r;

        if (m_dev < 0 && !Probe()) { Close(); return r; }

        if (m_batteryIdx > 0)
        {
            BYTE payload[16] = {};
            int n = LogiTransact(m_hid, (BYTE)m_dev, (BYTE)m_batteryIdx, 0, nullptr, 0, payload);
            if (n < 0) { OnFailure(); return r; }
            if (payload[0] >= 1 && payload[0] <= 100)
            {
                m_failCount = 0;
                r.level = payload[0];
                r.charging = payload[2] == 1 || payload[2] == 2 || payload[2] == 4;
                return r;
            }
            OnFailure();
            return r;
        }

        BYTE payload[16] = {};
        int n = LogiTransact(m_hid, (BYTE)m_dev, (BYTE)m_voltageIdx, 0, nullptr, 0, payload);
        if (n < 0) { OnFailure(); return r; }
        int mv = (payload[0] << 8) | payload[1];
        if (mv <= 0) { OnFailure(); return r; }
        m_failCount = 0;
        r.millivolts = mv;
        r.level = VoltageToPercent(mv);
        return r;
    }

    // 单次失败不丢掉设备索引，连续 3 次才重新探测
    void OnFailure()
    {
        if (++m_failCount >= 3) Reset();
    }

private:
    bool EnsureOpen()
    {
        if (m_hid != INVALID_HANDLE_VALUE) return true;

        HDEVINFO set = SetupDiGetClassDevsW(&kHidInterfaceGuid, nullptr, nullptr,
            DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
        if (set == INVALID_HANDLE_VALUE) return false;

        bool found = false;
        SP_DEVICE_INTERFACE_DATA ifd = {};
        ifd.cbSize = sizeof(ifd);
        for (DWORD i = 0; SetupDiEnumDeviceInterfaces(set, nullptr, &kHidInterfaceGuid, i, &ifd); ++i)
        {
            DWORD need = 0;
            SetupDiGetDeviceInterfaceDetailW(set, &ifd, nullptr, 0, &need, nullptr);
            if (need == 0) continue;
            std::vector<BYTE> buf(need);
            auto* detail = (PSP_DEVICE_INTERFACE_DETAIL_DATA_W)buf.data();
            detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
            if (!SetupDiGetDeviceInterfaceDetailW(set, &ifd, detail, need, &need, nullptr)) continue;

            HANDLE h = CreateFileW(detail->DevicePath, GENERIC_READ | GENERIC_WRITE,
                FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
            if (h == INVALID_HANDLE_VALUE) continue;

            HIDD_ATTRIBUTES attr = {};
            attr.Size = sizeof(attr);
            HIDP_CAPS caps = {};
            bool ok = HidD_GetAttributes(h, &attr) && attr.VendorID == 0x046D;
            if (ok)
            {
                PHIDP_PREPARSED_DATA pp = nullptr;
                if (HidD_GetPreparsedData(h, &pp))
                {
                    ok = HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS;
                    HidD_FreePreparsedData(pp);
                }
                else ok = false;
            }
            if (ok && caps.UsagePage == 0xFF00 && caps.InputReportByteLength == 20 && caps.OutputReportByteLength == 20)
            {
                m_hid = h;
                found = true;
                break;
            }
            CloseHandle(h);
        }
        SetupDiDestroyDeviceInfoList(set);
        return found;
    }

    bool Probe()
    {
        static const BYTE devs[] = { 1, 2, 0xFF };
        for (BYTE d : devs)
        {
            int idx = LogiFeature(m_hid, d, 0x1000);
            if (idx > 0) { m_dev = d; m_batteryIdx = idx; m_voltageIdx = 0; return true; }
            if (idx == -3) return false;

            idx = LogiFeature(m_hid, d, 0x1001);
            if (idx > 0) { m_dev = d; m_batteryIdx = 0; m_voltageIdx = idx; return true; }
            if (idx == -3) return false;
        }
        return false;
    }

    void Reset()
    {
        m_dev = -1;
        m_batteryIdx = 0;
        m_voltageIdx = 0;
    }

    void Close()
    {
        if (m_hid != INVALID_HANDLE_VALUE) CloseHandle(m_hid);
        m_hid = INVALID_HANDLE_VALUE;
        Reset();
    }

    HANDLE m_hid = INVALID_HANDLE_VALUE;
    int m_dev = -1;
    int m_batteryIdx = 0;
    int m_voltageIdx = 0;
    int m_lastLevel = -1;
    int m_lastMv = 0;
    ULONGLONG m_lastOk = 0;
    int m_failCount = 0;
};

//////////////////////////////////////////////////////////////////////////
// 后台采样线程（HID/SETUPAPI 的 I/O 不放在 UI 线程）

struct Snapshot
{
    int keyboard = -1;
    int mouse = -1;
    int mouseMv = 0;
    bool mouseStale = false;
};

static std::mutex g_mutex;
static Snapshot g_snapshot;
static std::thread g_worker;
static std::atomic<bool> g_stop{ false };
static std::atomic<bool> g_started{ false };
static LogitechMouse g_mouse;

static void WorkerLoop()
{
    int kb = -1;
    LogitechMouse::Result mr;
    int tick = 0;
    bool haveMouse = false;
    while (!g_stop.load())
    {
        if (tick % 5 == 0) kb = QueryKeyboard();        // 键盘每 5 秒
        // 鼠标：还没读到过值时每 5 秒重试，拿到值后降到每 60 秒一次
        if (tick % 60 == 0 || (!haveMouse && tick % 5 == 0))
        {
            mr = g_mouse.Poll();
            if (mr.level >= 0) haveMouse = true;
        }

        {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_snapshot.keyboard = kb;
            g_snapshot.mouse = mr.level;
            g_snapshot.mouseMv = mr.millivolts;
            g_snapshot.mouseStale = mr.stale;
        }

        for (int i = 0; i < 5 && !g_stop.load(); ++i)
            std::this_thread::sleep_for(std::chrono::seconds(1));
        tick += 5;
    }
}

//////////////////////////////////////////////////////////////////////////

class CValueItem : public IPluginItem
{
public:
    CValueItem(const wchar_t* name, const wchar_t* id, const wchar_t* label)
        : m_name(name), m_id(id), m_label(label) {}

    const wchar_t* GetItemName() const override { return m_name.c_str(); }
    const wchar_t* GetItemId() const override { return m_id.c_str(); }
    const wchar_t* GetItemLableText() const override { return m_label.c_str(); }
    const wchar_t* GetItemValueText() const override { return m_value.c_str(); }
    const wchar_t* GetItemValueSampleText() const override { return L"100%"; }

    void Set(int level)
    {
        if (level < 0)
            m_value = L"未连接";
        else
            m_value = std::to_wstring(level) + L"%";
    }

private:
    std::wstring m_name, m_id, m_label;
    std::wstring m_value = L"未连接";
};

class CPeripheralBatteryPlugin : public ITMPlugin
{
public:
    IPluginItem* GetItem(int index) override
    {
        if (index == 0) return &m_keyboardItem;
        if (index == 1) return &m_mouseItem;
        return nullptr;
    }

    void DataRequired() override
    {
        Snapshot snap;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            snap = g_snapshot;
        }

        m_keyboardItem.Set(snap.keyboard);
        m_mouseItem.Set(snap.mouse);

        if (snap.keyboard != m_lastKeyboard || snap.mouse != m_lastMouse)
        {
            m_lastKeyboard = snap.keyboard;
            m_lastMouse = snap.mouse;
            SYSTEMTIME t;
            GetLocalTime(&t);
            wchar_t buf[512] = {};
            swprintf(buf, 512, L"%04d-%02d-%02d %02d:%02d:%02d keyboard=%d mouse=%d mv=%d",
                t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond,
                snap.keyboard, snap.mouse, snap.mouseMv);
            AppendLog(buf);
        }

        std::wstring mouseText;
        if (snap.mouse < 0)
            mouseText = L"未连接";
        else
        {
            mouseText = std::to_wstring(snap.mouse) + L"%";
            if (snap.mouseMv > 0) mouseText += L"（" + std::to_wstring(snap.mouseMv) + L" mV）";
            if (snap.mouseStale) mouseText += L"（休眠中，最近读数）";
        }

        m_tooltip = L"NUT65 CU 键盘：" + (snap.keyboard < 0 ? std::wstring(L"未连接") : std::to_wstring(snap.keyboard) + L"%")
            + L"\nG Pro Wireless 鼠标：" + mouseText;
    }

    const wchar_t* GetInfo(PluginInfoIndex index) override
    {
        switch (index)
        {
        case TMI_NAME:        return L"外设电量（键盘 + 鼠标）";
        case TMI_DESCRIPTION: return L"显示 NUT65 CU 键盘（蓝牙）与罗技鼠标（Lightspeed 接收器）的电量";
        case TMI_AUTHOR:      return L"DeepSeek Harness";
        case TMI_COPYRIGHT:   return L"";
        case TMI_VERSION:     return L"2.1";
        case TMI_URL:         return L"";
        default:              return L"";
        }
    }

    const wchar_t* GetTooltipInfo() override { return m_tooltip.c_str(); }

    void StartWorker()
    {
        if (g_started.exchange(true)) return;
        g_stop.store(false);
        g_worker = std::thread(WorkerLoop);
        g_worker.detach();
    }

private:
    CValueItem m_keyboardItem{ L"键盘电量", L"Nut65Battery", L"键盘" };
    CValueItem m_mouseItem{ L"鼠标电量", L"LogiMouseBattery", L"鼠标" };
    int m_lastKeyboard = -2;
    int m_lastMouse = -2;
    std::wstring m_tooltip = L"正在读取…";
};

static CPeripheralBatteryPlugin g_plugin;

extern "C" __declspec(dllexport) ITMPlugin* TMPluginGetInstance()
{
    g_plugin.StartWorker();
    return &g_plugin;
}

BOOL APIENTRY DllMain(HMODULE, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_DETACH)
        g_stop.store(true);
    return TRUE;
}
