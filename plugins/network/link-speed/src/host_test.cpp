// host_test.cpp —— 本机自检宿主
// 用 LoadLibrary + GetProcAddress 模拟 TrafficMonitor 的加载流程，
// 验证 DLL 导出、接口版本、显示项目取值是否正常。
// 同时把结果以 UTF-8 写入 host_test_output.txt，便于在没有中文控制台的环境下核对。

#include <winsock2.h>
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
    if (line.empty())
    {
        g_log += "\n";
        return;
    }
    int len = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), static_cast<int>(line.size()),
                                  nullptr, 0, nullptr, nullptr);
    if (len <= 0)
        return;
    std::string utf8(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, line.c_str(), static_cast<int>(line.size()),
                        &utf8[0], len, nullptr, nullptr);
    g_log += utf8;
    g_log += "\n";
}

static void Check(bool condition, const wchar_t* what)
{
    Emit(std::wstring(condition ? L"  [ OK ] " : L"  [FAIL] ") + what);
    if (!condition)
        ++g_failures;
}

static std::wstring Widen(const wchar_t* value)
{
    return value == nullptr ? std::wstring(L"(null)") : std::wstring(value);
}

static void Print(const wchar_t* label, const std::wstring& value)
{
    Emit(std::wstring(L"  ") + label + L" = " + value);
}

static void WriteReport()
{
    wchar_t exe_path[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
    std::wstring dir(exe_path);
    size_t pos = dir.find_last_of(L"\\/");
    if (pos != std::wstring::npos)
        dir = dir.substr(0, pos + 1);
    std::wstring path = dir + L"host_test_output.txt";

    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return;
    DWORD written = 0;
    WriteFile(file, g_log.data(), static_cast<DWORD>(g_log.size()), &written, nullptr);
    CloseHandle(file);
}

int wmain(int argc, wchar_t** argv)
{
    SetConsoleOutputCP(CP_UTF8);

    const wchar_t* dll_path = (argc > 1) ? argv[1] : L"LinkSpeedPlugin.dll";

    HMODULE module = LoadLibraryW(dll_path);
    if (module == nullptr)
    {
        Emit(L"[FAIL] LoadLibrary 失败");
        WriteReport();
        return 2;
    }
    Emit(L"[ OK ] LoadLibrary 成功");

    TMPluginGetInstanceFn get_instance =
        reinterpret_cast<TMPluginGetInstanceFn>(GetProcAddress(module, "TMPluginGetInstance"));
    if (get_instance == nullptr)
    {
        Emit(L"[FAIL] 找不到导出函数 TMPluginGetInstance");
        WriteReport();
        return 3;
    }
    Check(true, L"导出函数 TMPluginGetInstance 存在");

    ITMPlugin* plugin = get_instance();
    if (plugin == nullptr)
    {
        Emit(L"[FAIL] TMPluginGetInstance 返回空指针");
        WriteReport();
        return 4;
    }
    Check(true, L"取得插件对象");

    int api_version = plugin->GetAPIVersion();
    Emit(L"  API 版本 = " + std::to_wstring(api_version) + L"（TrafficMonitor 1.86 期望 7）");
    Check(api_version == 7, L"API 版本匹配 1.86");

    Print(L"插件名称", Widen(plugin->GetInfo(ITMPlugin::TMI_NAME)));
    Print(L"插件说明", Widen(plugin->GetInfo(ITMPlugin::TMI_DESCRIPTION)));
    Print(L"插件版本", Widen(plugin->GetInfo(ITMPlugin::TMI_VERSION)));

    IPluginItem* item0 = plugin->GetItem(0);
    IPluginItem* item1 = plugin->GetItem(1);
    IPluginItem* item2 = plugin->GetItem(2);
    Check(item0 != nullptr, L"GetItem(0) 返回项目");
    Check(item1 != nullptr, L"GetItem(1) 返回项目");
    Check(item2 == nullptr, L"GetItem(2) 正确返回空指针");

    plugin->DataRequired();

    if (item0 != nullptr)
    {
        Print(L"项目0 名称", Widen(item0->GetItemName()));
        Print(L"项目0 ID", Widen(item0->GetItemId()));
        Print(L"项目0 标签", Widen(item0->GetItemLableText()));
        Print(L"项目0 数值", Widen(item0->GetItemValueText()));
        Print(L"项目0 示例", Widen(item0->GetItemValueSampleText()));
    }
    if (item1 != nullptr)
    {
        Print(L"项目1 名称", Widen(item1->GetItemName()));
        Print(L"项目1 数值", Widen(item1->GetItemValueText()));
    }

    Emit(L"  鼠标提示 = ");
    Emit(Widen(plugin->GetTooltipInfo()));

    plugin->DataRequired();
    Print(L"再次取值", Widen(item0->GetItemValueText()));

    Emit(L"  GetCommandCount = " + std::to_wstring(plugin->GetCommandCount()));
    Emit(L"  命令0 名称 = " + Widen(plugin->GetCommandName(0)));

    FreeLibrary(module);
    Emit(g_failures == 0 ? L"全部通过: 0 项失败" : L"存在失败: " + std::to_wstring(g_failures) + L" 项");
    WriteReport();
    return g_failures == 0 ? 0 : 1;
}
