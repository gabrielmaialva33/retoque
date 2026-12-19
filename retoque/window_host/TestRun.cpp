#include "pch.h"

#include "TestRun.h"

#include <wtsapi32.h>

namespace RetoqueWindowHost
{
namespace
{
bool InteractiveDesktop()
{
    USEROBJECTFLAGS flags {};
    DWORD bytes = 0;
    if (!GetUserObjectInformationW(GetProcessWindowStation(), UOI_FLAGS, &flags, sizeof(flags), &bytes) ||
        !(flags.dwFlags & WSF_VISIBLE))
        return false;
    LPWSTR data = nullptr;
    if (!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION, WTSConnectState, &data, &bytes))
        return false;
    const bool active =
        bytes >= sizeof(WTS_CONNECTSTATE_CLASS) && *reinterpret_cast<WTS_CONNECTSTATE_CLASS*>(data) == WTSActive;
    WTSFreeMemory(data);
    if (!active)
        return false;
    HDESK input = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!input)
        return false;
    wchar_t a[256] {}, b[256] {};
    const bool current =
        GetUserObjectInformationW(input, UOI_NAME, a, sizeof(a), &bytes) &&
        GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, b, sizeof(b), &bytes) &&
        wcscmp(a, b) == 0;
    CloseDesktop(input);
    return current;
}

LRESULT CALLBACK PatternProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_TIMER)
    {
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    }
    if (message != WM_PAINT)
        return DefWindowProcW(window, message, wparam, lparam);

    PAINTSTRUCT paint {};
    HDC dc = BeginPaint(window, &paint);
    RECT area {};
    GetClientRect(window, &area);
    auto brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    for (LONG i = 0; i < 8; ++i)
    {
        RECT bar { i * area.right / 8, 0, (i + 1) * area.right / 8, area.bottom };
        SetDCBrushColor(dc, RGB(i & 1 ? 190 : 30, i & 2 ? 170 : 35, i & 4 ? 210 : 45));
        FillRect(dc, &bar, brush);
    }
    const LONG x = LONG((GetTickCount64() / 4) % 1024) - 64;
    RECT box { x, 100, x + 64, 440 };
    FillRect(dc, &box, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
    EndPaint(window, &paint);
    return 0;
}
} // namespace

TestRun::~TestRun()
{
    if (source && IsWindow(source))
        DestroyWindow(source);
    if (report_ != INVALID_HANDLE_VALUE)
        CloseHandle(report_);
}

bool TestRun::Open(const Protocol::Options& options, const std::wstring& path)
{
    stats.overlay = options.overlay;
    stats.seconds = options.seconds;
    report_ = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    return report_ != INVALID_HANDLE_VALUE;
}

bool TestRun::StartSource()
{
    if (!InteractiveDesktop())
    {
        stats.stage = "desktop";
        stats.error = "No active interactive desktop; run locally in an unlocked Windows session, not over SSH.";
        return false;
    }
    stats.stage = "pattern";
    WNDCLASSW wc {};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = PatternProc;
    wc.lpszClassName = L"RetoqueWindowTestPattern";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (RegisterClassW(&wc))
        source = CreateWindowExW(0, wc.lpszClassName, L"Retoque moving test pattern", WS_POPUP, 32, 64, 960, 540,
                                 nullptr, nullptr, wc.hInstance, nullptr);
    if (!source || !SetTimer(source, 1, 16, nullptr))
    {
        stats.error = "Cannot start the moving pattern (Win32 error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    ShowWindow(source, SW_SHOWNOACTIVATE);
    UpdateWindow(source);
    return true;
}

void TestRun::SampleMemory(IDXGIAdapter1* adapter)
{
    ComPtr<IDXGIAdapter3> query;
    DXGI_QUERY_VIDEO_MEMORY_INFO info {};
    HRESULT hr = adapter->QueryInterface(IID_PPV_ARGS(&query));
    if (SUCCEEDED(hr))
        hr = query->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info);
    if (SUCCEEDED(hr))
        stats.Memory(info.CurrentUsage, info.Budget);
    else
        stats.memoryError = hr;
}

int TestRun::Finish(int hostExit)
{
    const auto json = stats.Json(hostExit);
    DWORD written = 0;
    const bool saved = WriteFile(report_, json.data(), DWORD(json.size()), &written, nullptr) &&
                       written == json.size() && FlushFileBuffers(report_);
    CloseHandle(report_);
    report_ = INVALID_HANDLE_VALUE;
    if (!saved)
    {
        fputs("Could not write the self-test report.\n", stderr);
        return 1;
    }
    fwrite(json.data(), 1, json.size(), stdout);
    fflush(stdout);
    return stats.Evaluate(hostExit).code;
}
} // namespace RetoqueWindowHost
