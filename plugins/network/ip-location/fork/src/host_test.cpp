// host_test.cpp —— IPLocationPlugin 自检宿主
// 模拟 TrafficMonitor 的加载流程，并验证本地新增的「立即刷新 IP」命令：
//   1) 导出函数、API 版本、显示项目
//   2) GetCommandCount / GetCommandName
//   3) 调 OnPluginCommand 后确实重新查询，提示里的「更新时间」变新

#include <windows.h>
#include <cstdio>
#include <cwchar>
#include <string>

#include "PluginInterface.h"

typedef ITMPlugin* (*TMPluginGetInstanceFn)();

static int g_failures = 0;
static std::string g_log;

static void Emit(const std::wstring& line)
{
    std::wprintf(L"%ls\n", line.c_str());
    int len = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), static_cast<int>(line.size()),
                                  nullptr, 0, nullptr, nullptr);
    if (len > 0)
    {
        std::string utf8(static_cast<size_t>(len), '\0');
        WideCharToMultiByte(CP_UTF8, 0, line.c_str(), static_cast<int>(line.size()),
                            &utf8[0], len, nullptr, nullptr);
        g_log += utf8;
        g_log += "\n";
    }
}

static void Check(bool ok, const wchar_t* what)
{
    Emit(std::wstring(ok ? L"  [ OK ] " : L"  [FAIL] ") + what);
    if (!ok) ++g_failures;
}

static std::wstring W(const wchar_t* s) { return s ? std::wstring(s) : std::wstring(L"(null)"); }

static void WriteReport()
{
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring p(path);
    const size_t pos = p.find_last_of(L"\\/");
    if (pos != std::wstring::npos) p = p.substr(0, pos + 1);
    p += L"ip_host_test_output.txt";
    HANDLE f = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(f, g_log.data(), static_cast<DWORD>(g_log.size()), &written, nullptr);
    CloseHandle(f);
}

// 取提示里的某一行（以 prefix 开头）
static std::wstring TooltipLine(const std::wstring& tip, const wchar_t* prefix)
{
    const std::wstring key(prefix);
    size_t at = tip.find(key);
    if (at == std::wstring::npos) return {};
    size_t end = tip.find(L"\r\n", at);
    if (end == std::wstring::npos) end = tip.size();
    return tip.substr(at, end - at);
}

// 反复喂 DataRequired，直到 predicate 满足或超时
template <typename Pred>
static bool Pump(ITMPlugin* plugin, int timeoutMs, Pred pred, std::wstring& tipOut)
{
    const DWORD start = GetTickCount();
    while (GetTickCount() - start < static_cast<DWORD>(timeoutMs))
    {
        plugin->DataRequired();
        tipOut = W(plugin->GetTooltipInfo());
        if (pred(tipOut)) return true;
        Sleep(100);
    }
    plugin->DataRequired();
    tipOut = W(plugin->GetTooltipInfo());
    return pred(tipOut);
}

int wmain(int argc, wchar_t** argv)
{
    SetConsoleOutputCP(CP_UTF8);
    const wchar_t* dllPath = (argc > 1) ? argv[1] : L"IPLocationPlugin.dll";

    HMODULE mod = LoadLibraryW(dllPath);
    if (!mod) { Emit(L"[FAIL] LoadLibrary 失败"); WriteReport(); return 2; }
    Emit(L"[ OK ] LoadLibrary 成功");

    TMPluginGetInstanceFn get = reinterpret_cast<TMPluginGetInstanceFn>(
        GetProcAddress(mod, "TMPluginGetInstance"));
    if (!get) { Emit(L"[FAIL] 找不到 TMPluginGetInstance"); WriteReport(); return 3; }
    Check(true, L"导出函数 TMPluginGetInstance 存在");

    ITMPlugin* plugin = get();
    Check(plugin != nullptr, L"取得插件对象");
    if (!plugin) { WriteReport(); return 4; }

    // 把 exe 所在目录当作配置目录交给插件，插件会在这里写 IPLocationPlugin.log
    {
        wchar_t self[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        std::wstring dir(self);
        const size_t cut = dir.find_last_of(L"\\/");
        if (cut != std::wstring::npos) dir = dir.substr(0, cut + 1);
        plugin->OnExtenedInfo(ITMPlugin::EI_CONFIG_DIR, dir.c_str());
        Emit(L"  配置目录 = " + dir);
    }

    const int api = plugin->GetAPIVersion();
    Emit(L"  API 版本 = " + std::to_wstring(api));
    Check(api == 7, L"API 版本匹配 1.86");

    Emit(L"  插件名称 = " + W(plugin->GetInfo(ITMPlugin::TMI_NAME)));
    Emit(L"  插件说明 = " + W(plugin->GetInfo(ITMPlugin::TMI_DESCRIPTION)));
    Emit(L"  插件版本 = " + W(plugin->GetInfo(ITMPlugin::TMI_VERSION)));

    // ---- 命令 ----
    const int commands = plugin->GetCommandCount();
    Emit(L"  GetCommandCount = " + std::to_wstring(commands));
    Check(commands == 1, L"命令数量为 1");
    for (int i = 0; i < commands; ++i)
        Emit(L"  命令" + std::to_wstring(i) + L" 名称 = " + W(plugin->GetCommandName(i)));
    Check(commands > 0 && std::wstring(plugin->GetCommandName(0)) == L"立即刷新 IP",
          L"命令 0 名称是「立即刷新 IP」");

    // ---- 等首次查询 + 地理信息都落定 ----
    std::wstring tip;
    const bool settled = Pump(plugin, 25000, [](const std::wstring& t) {
        return t.find(L"更新时间: ") != std::wstring::npos &&
               (t.find(L"国家: ") != std::wstring::npos || t.find(L"Failed") != std::wstring::npos);
    }, tip);
    Emit(L"  首次提示 = " + tip);
    Check(settled, L"首次查询（IP + 归属地）已完成");

    const std::wstring value = W(plugin->GetItem(0)->GetItemValueText());
    Emit(L"  首次取值 = " + value);
    Check(value != L"Loading..." && !value.empty(), L"已经拿到首次查询结果");

    const std::wstring timeBefore = TooltipLine(tip, L"更新时间: ");
    Emit(L"  刷新前 " + timeBefore);

    // ---- 触发刷新 ----
    Sleep(1200); // 让时间戳跨秒
    const DWORD before = GetTickCount();
    plugin->OnPluginCommand(0, nullptr, nullptr);

    const std::wstring tipPending = W(plugin->GetTooltipInfo());
    Emit(L"  点刷新后立即提示 = " + tipPending);
    Check(tipPending.find(L"手动刷新中") != std::wstring::npos,
          L"点击后立即给出「手动刷新中」反馈");

    // 等新时间戳出现（且刷新中的挂起提示消失）
    std::wstring tipAfter;
    const bool refreshed = Pump(plugin, 20000, [&](const std::wstring& t) {
        return t.find(L"手动刷新中") == std::wstring::npos &&
               !TooltipLine(t, L"更新时间: ").empty() &&
               TooltipLine(t, L"更新时间: ") != timeBefore;
    }, tipAfter);
    Emit(L"  刷新后提示 = " + tipAfter);
    Emit(L"  刷新耗时 = " + std::to_wstring(GetTickCount() - before) + L" ms");
    Check(refreshed, L"刷新后「更新时间」变新（说明真的重新查询了）");

    const std::wstring valueAfter = W(plugin->GetItem(0)->GetItemValueText());
    Emit(L"  刷新后取值 = " + valueAfter);
    Check(!valueAfter.empty() && valueAfter != L"Loading...", L"刷新后仍有可用取值");

    FreeLibrary(mod);
    Emit(g_failures == 0 ? L"全部通过: 0 项失败" : L"存在失败: " + std::to_wstring(g_failures) + L" 项");
    WriteReport();
    return g_failures == 0 ? 0 : 1;
}
