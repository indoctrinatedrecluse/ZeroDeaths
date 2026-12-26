// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.
//
// Zero Deaths Native Windows Installer (Theme-Consistent Obsidian / Crimson / Bone GUI)
// Supports custom install dir, auto-detecting existing install dir on /UPDATE,
// Desktop shortcut, Start Menu shortcut, Pin to Taskbar (unchecked by default),
// Launch post-install, Control Panel uninstall entry, and self-uninstall preserving
// HKCU\Software\ZeroDeaths\License and HKCU\Software\ZeroDeaths\Secrets.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")

namespace fs = std::filesystem;

namespace {

constexpr const wchar_t* kAppName = L"Zero Deaths";
constexpr const wchar_t* kAppVersion = L"0.1.0";
constexpr const wchar_t* kInstallRegKey = L"Software\\ZeroDeaths";
constexpr const wchar_t* kUninstallRegKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\ZeroDeaths";

constexpr COLORREF kBgAbyss   = RGB(11, 13, 18);
constexpr COLORREF kBgPanel   = RGB(20, 24, 34);
constexpr COLORREF kCrimson   = RGB(212, 51, 68);
constexpr COLORREF kBone      = RGB(234, 228, 215);
constexpr COLORREF kAsh       = RGB(150, 146, 136);

HBRUSH gBgBrush = nullptr;
HBRUSH gPanelBrush = nullptr;
HFONT gTitleFont = nullptr;
HFONT gBodyFont = nullptr;

HWND gDirEdit = nullptr;
HWND gChkDesktop = nullptr;
HWND gChkStartMenu = nullptr;
HWND gChkTaskbar = nullptr;
HWND gChkLaunch = nullptr;
HWND gStatusLabel = nullptr;
HWND gProgress = nullptr;
HWND gInstallBtn = nullptr;

bool gSilentMode = false;
bool gUpdateMode = false;
bool gUninstallMode = false;
std::wstring gCleanupPath;

std::wstring readRegString(HKEY root, const wchar_t* subkey, const wchar_t* value) {
    HKEY h = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &h) != ERROR_SUCCESS) return {};
    wchar_t buf[MAX_PATH]{};
    DWORD sz = sizeof(buf), type = 0;
    std::wstring out;
    if (RegQueryValueExW(h, value, nullptr, &type, reinterpret_cast<BYTE*>(buf), &sz) == ERROR_SUCCESS &&
        type == REG_SZ) {
        out = buf;
    }
    RegCloseKey(h);
    return out;
}

void writeRegString(HKEY root, const wchar_t* subkey, const wchar_t* value, const std::wstring& data) {
    HKEY h = nullptr;
    if (RegCreateKeyExW(root, subkey, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &h, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(h, value, 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(data.c_str()),
                       static_cast<DWORD>((data.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(h);
    }
}

void writeRegDword(HKEY root, const wchar_t* subkey, const wchar_t* value, DWORD data) {
    HKEY h = nullptr;
    if (RegCreateKeyExW(root, subkey, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &h, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(h, value, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&data), sizeof(data));
        RegCloseKey(h);
    }
}

std::wstring defaultInstallDir() {
    const std::wstring existing = readRegString(HKEY_CURRENT_USER, kInstallRegKey, L"InstallDir");
    if (!existing.empty()) return existing;
    wchar_t localApp[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", localApp, MAX_PATH) > 0) {
        return std::wstring(localApp) + L"\\Programs\\ZeroDeaths";
    }
    return L"C:\\Program Files\\ZeroDeaths";
}

bool createShortcut(const fs::path& linkPath, const fs::path& targetExe, const fs::path& workDir, const wchar_t* desc) {
    IShellLinkW* psl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                reinterpret_cast<void**>(&psl)))) {
        return false;
    }
    psl->SetPath(targetExe.c_str());
    psl->SetWorkingDirectory(workDir.c_str());
    psl->SetDescription(desc);
    psl->SetIconLocation(targetExe.c_str(), 0);

    IPersistFile* ppf = nullptr;
    bool ok = false;
    if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&ppf)))) {
        std::error_code ec;
        fs::create_directories(linkPath.parent_path(), ec);
        ok = SUCCEEDED(ppf->Save(linkPath.c_str(), TRUE));
        ppf->Release();
    }
    psl->Release();
    return ok;
}

fs::path getKnownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    fs::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) {
        out = p;
        CoTaskMemFree(p);
    }
    return out;
}

fs::path currentExeDir() {
    wchar_t buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return fs::path(buf).parent_path();
}

void performUninstall() {
    const std::wstring dirStr = readRegString(HKEY_CURRENT_USER, kInstallRegKey, L"InstallDir");
    const fs::path installDir = dirStr.empty() ? currentExeDir() : fs::path(dirStr);

    // Remove shortcuts
    std::error_code ec;
    fs::remove(getKnownFolder(FOLDERID_Desktop) / L"Zero Deaths.lnk", ec);
    fs::remove(getKnownFolder(FOLDERID_Programs) / L"Zero Deaths.lnk", ec);

    // Remove Uninstall entry ONLY — intentionally preserve License & Secrets keys!
    RegDeleteKeyW(HKEY_CURRENT_USER, kUninstallRegKey);
    HKEY h = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kInstallRegKey, 0, KEY_SET_VALUE, &h) == ERROR_SUCCESS) {
        RegDeleteValueW(h, L"InstallDir");
        RegDeleteValueW(h, L"Version");
        RegCloseKey(h);
    }

    // Remove installed files (except self while running — deferred cmd cleanup)
    if (fs::is_directory(installDir, ec)) {
        for (const auto& entry : fs::directory_iterator(installDir, ec)) {
            if (entry.path().filename() == L"ZeroDeaths-Uninstall.exe") continue;
            fs::remove_all(entry.path(), ec);
        }
    }
    MessageBoxW(nullptr,
                L"Zero Deaths has been uninstalled.\n\nNote: Encrypted license and API key vault entries were preserved.",
                L"Zero Deaths Uninstall", MB_OK | MB_ICONINFORMATION);
}

bool performInstall(const fs::path& destDir, bool mkDesktop, bool mkStartMenu, bool pinTaskbar, bool launchAfter) {
    const fs::path srcDir = currentExeDir();
    std::error_code ec;
    fs::create_directories(destDir, ec);
    if (gStatusLabel) SetWindowTextW(gStatusLabel, L"Copying Zero Deaths files...");
    if (gProgress) SendMessageW(gProgress, PBM_SETPOS, 25, 0);

    // Copy payload from beside installer OR payload/ subfolder
    const fs::path payloadRoot = fs::is_directory(srcDir / L"payload", ec) ? (srcDir / L"payload") : srcDir;
    const std::vector<std::wstring> skipFiles = {L"ZeroDeaths-Setup.exe", L"ZeroDeaths-Setup-win-x64.exe"};
    for (const auto& entry : fs::recursive_directory_iterator(payloadRoot, ec)) {
        const auto rel = fs::relative(entry.path(), payloadRoot, ec);
        if (ec) continue;
        bool skip = false;
        for (const auto& sf : skipFiles) {
            if (entry.path().filename() == sf) { skip = true; break; }
        }
        if (skip) continue;
        const fs::path target = destDir / rel;
        if (entry.is_directory(ec)) {
            fs::create_directories(target, ec);
        } else if (entry.is_regular_file(ec)) {
            fs::create_directories(target.parent_path(), ec);
            fs::copy_file(entry.path(), target, fs::copy_options::overwrite_existing, ec);
        }
    }
    if (gProgress) SendMessageW(gProgress, PBM_SETPOS, 65, 0);

    // Copy installer as uninstaller
    wchar_t selfPath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
    const fs::path uninstallExe = destDir / L"ZeroDeaths-Uninstall.exe";
    fs::copy_file(selfPath, uninstallExe, fs::copy_options::overwrite_existing, ec);

    const fs::path appExe = destDir / L"ZeroDeaths.exe";

    // Write InstallDir & Control Panel Uninstall entry (never touches License / Secrets!)
    writeRegString(HKEY_CURRENT_USER, kInstallRegKey, L"InstallDir", destDir.wstring());
    writeRegString(HKEY_CURRENT_USER, kInstallRegKey, L"Version", kAppVersion);

    writeRegString(HKEY_CURRENT_USER, kUninstallRegKey, L"DisplayName", L"Zero Deaths C/C++ IDE");
    writeRegString(HKEY_CURRENT_USER, kUninstallRegKey, L"DisplayVersion", kAppVersion);
    writeRegString(HKEY_CURRENT_USER, kUninstallRegKey, L"Publisher", L"Abhishek Mitra (indoctrinatedrecluse)");
    writeRegString(HKEY_CURRENT_USER, kUninstallRegKey, L"InstallLocation", destDir.wstring());
    writeRegString(HKEY_CURRENT_USER, kUninstallRegKey, L"DisplayIcon", appExe.wstring());
    writeRegString(HKEY_CURRENT_USER, kUninstallRegKey, L"UninstallString", L"\"" + uninstallExe.wstring() + L"\" /UNINSTALL");
    writeRegDword(HKEY_CURRENT_USER, kUninstallRegKey, L"NoModify", 1);
    writeRegDword(HKEY_CURRENT_USER, kUninstallRegKey, L"NoRepair", 1);

    if (mkDesktop) {
        createShortcut(getKnownFolder(FOLDERID_Desktop) / L"Zero Deaths.lnk",
                       appExe, destDir, L"Zero Deaths C/C++ IDE");
    }
    if (mkStartMenu) {
        createShortcut(getKnownFolder(FOLDERID_Programs) / L"Zero Deaths.lnk",
                       appExe, destDir, L"Zero Deaths C/C++ IDE");
    }
    if (pinTaskbar) {
        // Best-effort Windows taskbar pin folder copy (user explicitly opted in)
        const fs::path tb = getKnownFolder(FOLDERID_RoamingAppData) /
                            L"Microsoft\\Internet Explorer\\Quick Launch\\User Pinned\\TaskBar\\Zero Deaths.lnk";
        createShortcut(tb, appExe, destDir, L"Zero Deaths C/C++ IDE");
    }

    if (gProgress) SendMessageW(gProgress, PBM_SETPOS, 100, 0);
    if (gStatusLabel) SetWindowTextW(gStatusLabel, L"Installation complete!");

    if (!gCleanupPath.empty()) {
        // Best-effort cleanup of temp downloaded installer file after exit
        const std::wstring cmd = L"/c ping -n 2 127.0.0.1 >nul & del /f /q \"" + gCleanupPath + L"\"";
        ShellExecuteW(nullptr, L"open", L"cmd.exe", cmd.c_str(), nullptr, SW_HIDE);
    }

    if (launchAfter && fs::exists(appExe, ec)) {
        ShellExecuteW(nullptr, L"open", appExe.c_str(), nullptr, destDir.c_str(), SW_SHOWNORMAL);
    }
    return true;
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        gBgBrush = CreateSolidBrush(kBgAbyss);
        gPanelBrush = CreateSolidBrush(kBgPanel);
        gTitleFont = CreateFontW(26, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_OUTLINE_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, VARIABLE_PITCH, L"Segoe UI");
        gBodyFont = CreateFontW(15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_OUTLINE_PRECIS, CLIP_DEFAULT_PRECIS,
                                CLEARTYPE_QUALITY, VARIABLE_PITCH, L"Segoe UI");

        HWND hTitle = CreateWindowW(L"STATIC", L"ZERO DEATHS  —  SETUP v0.1.0",
                                    WS_VISIBLE | WS_CHILD, 24, 18, 490, 34, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(hTitle, WM_SETFONT, reinterpret_cast<WPARAM>(gTitleFont), TRUE);

        HWND hSub = CreateWindowW(L"STATIC", L"Install Location (auto-detected on update):",
                                  WS_VISIBLE | WS_CHILD, 24, 62, 420, 20, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(hSub, WM_SETFONT, reinterpret_cast<WPARAM>(gBodyFont), TRUE);

        const std::wstring defDir = defaultInstallDir();
        gDirEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", defDir.c_str(),
                                   WS_VISIBLE | WS_CHILD | ES_AUTOHSCROLL, 24, 86, 396, 26, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(gDirEdit, WM_SETFONT, reinterpret_cast<WPARAM>(gBodyFont), TRUE);

        HWND hBrowse = CreateWindowW(L"BUTTON", L"Browse...",
                                     WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON, 428, 86, 86, 26,
                                     hwnd, reinterpret_cast<HMENU>(101), nullptr, nullptr);
        SendMessageW(hBrowse, WM_SETFONT, reinterpret_cast<WPARAM>(gBodyFont), TRUE);

        gChkDesktop = CreateWindowW(L"BUTTON", L"Create Desktop shortcut",
                                    WS_VISIBLE | WS_CHILD | BS_AUTOCHECKBOX, 24, 128, 300, 22, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(gChkDesktop, BM_SETCHECK, BST_CHECKED, 0);
        SendMessageW(gChkDesktop, WM_SETFONT, reinterpret_cast<WPARAM>(gBodyFont), TRUE);

        gChkStartMenu = CreateWindowW(L"BUTTON", L"Create Start Menu shortcut",
                                      WS_VISIBLE | WS_CHILD | BS_AUTOCHECKBOX, 24, 154, 300, 22, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(gChkStartMenu, BM_SETCHECK, BST_CHECKED, 0);
        SendMessageW(gChkStartMenu, WM_SETFONT, reinterpret_cast<WPARAM>(gBodyFont), TRUE);

        gChkTaskbar = CreateWindowW(L"BUTTON", L"Pin to Taskbar (unchecked by default)",
                                    WS_VISIBLE | WS_CHILD | BS_AUTOCHECKBOX, 24, 180, 320, 22, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(gChkTaskbar, BM_SETCHECK, BST_UNCHECKED, 0);
        SendMessageW(gChkTaskbar, WM_SETFONT, reinterpret_cast<WPARAM>(gBodyFont), TRUE);

        gChkLaunch = CreateWindowW(L"BUTTON", L"Launch Zero Deaths after installation",
                                   WS_VISIBLE | WS_CHILD | BS_AUTOCHECKBOX, 24, 206, 320, 22, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(gChkLaunch, BM_SETCHECK, BST_CHECKED, 0);
        SendMessageW(gChkLaunch, WM_SETFONT, reinterpret_cast<WPARAM>(gBodyFont), TRUE);

        gProgress = CreateWindowExW(0, PROGRESS_CLASSW, nullptr, WS_VISIBLE | WS_CHILD,
                                    24, 244, 490, 16, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(gProgress, PBM_SETRANGE, 0, MAKELPARAM(0, 100));

        gStatusLabel = CreateWindowW(L"STATIC", L"Ready to install. License keys survive reinstalls/updates.",
                                     WS_VISIBLE | WS_CHILD, 24, 268, 490, 22, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(gStatusLabel, WM_SETFONT, reinterpret_cast<WPARAM>(gBodyFont), TRUE);

        gInstallBtn = CreateWindowW(L"BUTTON", gUpdateMode ? L"Update Now" : L"Install Zero Deaths",
                                    WS_VISIBLE | WS_CHILD | BS_DEFPUSHBUTTON, 324, 300, 190, 34,
                                    hwnd, reinterpret_cast<HMENU>(102), nullptr, nullptr);
        SendMessageW(gInstallBtn, WM_SETFONT, reinterpret_cast<WPARAM>(gBodyFont), TRUE);

        HWND hCancel = CreateWindowW(L"BUTTON", L"Cancel",
                                     WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON, 220, 300, 92, 34,
                                     hwnd, reinterpret_cast<HMENU>(103), nullptr, nullptr);
        SendMessageW(hCancel, WM_SETFONT, reinterpret_cast<WPARAM>(gBodyFont), TRUE);
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        HDC hdc = reinterpret_cast<HDC>(wp);
        SetTextColor(hdc, kBone);
        SetBkColor(hdc, kBgAbyss);
        return reinterpret_cast<LRESULT>(gBgBrush);
    }
    case WM_CTLCOLORBTN: {
        HDC hdc = reinterpret_cast<HDC>(wp);
        SetTextColor(hdc, kBone);
        SetBkColor(hdc, kBgAbyss);
        return reinterpret_cast<LRESULT>(gBgBrush);
    }
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        FillRect(hdc, &rc, gBgBrush);
        RECT stripe{0, 0, rc.right, 4};
        HBRUSH red = CreateSolidBrush(kCrimson);
        FillRect(hdc, &stripe, red);
        DeleteObject(red);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_COMMAND: {
        const int id = LOWORD(wp);
        if (id == 101) {
            BROWSEINFOW bi{};
            bi.hwndOwner = hwnd;
            bi.lpszTitle = L"Select Zero Deaths Install Directory";
            bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
            if (PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi)) {
                wchar_t path[MAX_PATH]{};
                if (SHGetPathFromIDListW(pidl, path)) {
                    SetWindowTextW(gDirEdit, (fs::path(path) / L"ZeroDeaths").c_str());
                }
                CoTaskMemFree(pidl);
            }
        } else if (id == 102) {
            wchar_t dirBuf[MAX_PATH]{};
            GetWindowTextW(gDirEdit, dirBuf, MAX_PATH);
            const bool desk = (SendMessageW(gChkDesktop, BM_GETCHECK, 0, 0) == BST_CHECKED);
            const bool sm   = (SendMessageW(gChkStartMenu, BM_GETCHECK, 0, 0) == BST_CHECKED);
            const bool tb   = (SendMessageW(gChkTaskbar, BM_GETCHECK, 0, 0) == BST_CHECKED);
            const bool laun = (SendMessageW(gChkLaunch, BM_GETCHECK, 0, 0) == BST_CHECKED);
            EnableWindow(gInstallBtn, FALSE);
            performInstall(dirBuf, desk, sm, tb, laun);
            DestroyWindow(hwnd);
        } else if (id == 103) {
            DestroyWindow(hwnd);
        }
        return 0;
    }
    case WM_DESTROY:
        if (gBgBrush) DeleteObject(gBgBrush);
        if (gPanelBrush) DeleteObject(gPanelBrush);
        if (gTitleFont) DeleteObject(gTitleFont);
        if (gBodyFont) DeleteObject(gBodyFont);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int nCmdShow) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    InitCommonControls();

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i];
        if (a == L"/SILENT" || a == L"--silent") gSilentMode = true;
        else if (a == L"/UPDATE" || a == L"--update") gUpdateMode = true;
        else if (a == L"/UNINSTALL" || a == L"--uninstall") gUninstallMode = true;
        else if ((a == L"/CLEANUP" || a == L"--cleanup") && i + 1 < argc) gCleanupPath = argv[++i];
    }
    if (argv) LocalFree(argv);

    if (gUninstallMode) {
        performUninstall();
        CoUninitialize();
        return 0;
    }
    if (gSilentMode || gUpdateMode) {
        performInstall(defaultInstallDir(), true, true, false, true);
        CoUninitialize();
        return 0;
    }

    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = L"ZeroDeathsSetupWnd";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    wc.hbrBackground = CreateSolidBrush(kBgAbyss);
    RegisterClassW(&wc);

    const int w = 552, h = 390;
    const int sx = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    const int sy = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"Zero Deaths Setup v0.1.0",
                                WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                                sx, sy, w, h, nullptr, nullptr, hInst, nullptr);
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    CoUninitialize();
    return 0;
}
