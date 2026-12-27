// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.
//
// Zero Deaths Native Standalone Self-Extracting Windows Installer (SFX)
// Theme-Consistent Obsidian / Crimson / Bone GUI (zero console window).
//
// Payload format (appended to the end of ZeroDeaths-Setup-win-x64.exe):
//   [EXE stub bytes (payloadOffset bytes)]
//   [ZIP payload bytes (payloadSize bytes)]
//   [uint64_t payloadOffset (LE)]
//   [uint64_t payloadSize   (LE)]
//   [char magic[8] = "ZDSETUP1"]
//
// Supports:
//   - Custom install dir (auto-detects existing install dir on /UPDATE)
//   - Desktop shortcut (ON), Start Menu shortcut (ON), Pin to Taskbar (OFF), Launch (ON)
//   - Control Panel uninstall entry; strips SFX payload when creating ZeroDeaths-Uninstall.exe
//   - Self-uninstall preserving HKCU\Software\ZeroDeaths\License and Secrets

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
#include <tlhelp32.h>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")

#ifndef ZD_APP_VERSION
#define ZD_APP_VERSION "0.4.0"
#endif
#define ZD_WIDEN_IMPL(x) L##x
#define ZD_WIDEN(x) ZD_WIDEN_IMPL(x)

namespace fs = std::filesystem;

namespace {

constexpr const wchar_t* kAppVersion = ZD_WIDEN(ZD_APP_VERSION);
constexpr const wchar_t* kInstallRegKey = L"Software\\ZeroDeaths";
constexpr const wchar_t* kUninstallRegKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\ZeroDeaths";
constexpr const char kSfxMagic[8] = {'Z', 'D', 'S', 'E', 'T', 'U', 'P', '1'};
constexpr std::uint64_t kSfxFooterSize = 8 + 8 + 8;

constexpr COLORREF kBgAbyss = RGB(11, 13, 18);
constexpr COLORREF kBgPanel = RGB(20, 24, 34);
constexpr COLORREF kCrimson = RGB(212, 51, 68);
constexpr COLORREF kBone    = RGB(234, 228, 215);

HBRUSH gBgBrush = nullptr;
HBRUSH gPanelBrush = nullptr;
HFONT gTitleFont = nullptr;
HFONT gBodyFont = nullptr;

HWND gDirEdit = nullptr;
HWND gChkDesktop = nullptr;
HWND gChkStartMenu = nullptr;
HWND gChkTaskbar = nullptr;
HWND gChkLaunch = nullptr;
HWND gChkContextMenu = nullptr;
HWND gStatusLabel = nullptr;
HWND gProgress = nullptr;
HWND gInstallBtn = nullptr;

bool gSilentMode = false;
bool gUpdateMode = false;
bool gUninstallMode = false;
std::wstring gCleanupPath;
std::wstring gExplicitDir;

struct SfxInfo {
    bool found = false;
    std::uint64_t payloadOffset = 0;
    std::uint64_t payloadSize = 0;
};

/// Returns the PE Security (Authenticode) table file offset if signed, else fileSize.
std::uint64_t findSfxEndOffset(std::ifstream& in, std::uint64_t fileSize) {
    if (fileSize < 0x100) return fileSize;
    in.seekg(0x3C, std::ios::beg);
    std::uint32_t peOff = 0;
    in.read(reinterpret_cast<char*>(&peOff), 4);
    if (!in || peOff + 24 + 144 > fileSize) return fileSize;

    // Optional Header Magic at peOff + 24: 0x020B = PE32+, 0x010B = PE32
    in.seekg(static_cast<std::streamoff>(peOff + 24), std::ios::beg);
    std::uint16_t magic = 0;
    in.read(reinterpret_cast<char*>(&magic), 2);
    const std::uint64_t secDirOff = (magic == 0x020B) ? (peOff + 24 + 144) : (peOff + 24 + 128);
    if (secDirOff + 8 > fileSize) return fileSize;

    in.seekg(static_cast<std::streamoff>(secDirOff), std::ios::beg);
    std::uint32_t certFileOff = 0;
    std::uint32_t certSize = 0;
    in.read(reinterpret_cast<char*>(&certFileOff), 4);
    in.read(reinterpret_cast<char*>(&certSize), 4);
    if (in && certFileOff > kSfxFooterSize && certSize > 0 &&
        static_cast<std::uint64_t>(certFileOff) + certSize <= fileSize) {
        return static_cast<std::uint64_t>(certFileOff);
    }
    return fileSize;
}

SfxInfo probeSfxFooter(const fs::path& exePath) {
    SfxInfo info;
    std::ifstream in(exePath, std::ios::binary | std::ios::ate);
    if (!in.is_open()) return info;
    const auto fileSize = static_cast<std::uint64_t>(in.tellg());
    if (fileSize <= kSfxFooterSize) return info;

    auto tryAt = [&](std::uint64_t endOff) -> bool {
        if (endOff <= kSfxFooterSize || endOff > fileSize) return false;
        in.seekg(static_cast<std::streamoff>(endOff - kSfxFooterSize), std::ios::beg);
        std::uint64_t offset = 0;
        std::uint64_t size = 0;
        char magic[8]{};
        in.read(reinterpret_cast<char*>(&offset), 8);
        in.read(reinterpret_cast<char*>(&size), 8);
        in.read(magic, 8);
        if (!in) return false;
        if (std::memcmp(magic, kSfxMagic, 8) != 0) return false;
        if (offset == 0 || size == 0) return false;
        if (offset + size + kSfxFooterSize != endOff) return false;
        info.found = true;
        info.payloadOffset = offset;
        info.payloadSize = size;
        return true;
    };

    if (tryAt(fileSize)) return info;
    const std::uint64_t peEnd = findSfxEndOffset(in, fileSize);
    if (peEnd != fileSize) {
        // signtool may 8-byte-align before appending PKCS#7 certificate table
        for (std::uint64_t pad = 0; pad <= 16; ++pad) {
            if (peEnd > pad && tryAt(peEnd - pad)) return info;
        }
    }
    return info;
}

bool extractRangeToFile(const fs::path& srcPath, std::uint64_t offset, std::uint64_t size, const fs::path& destPath) {
    std::ifstream in(srcPath, std::ios::binary);
    if (!in.is_open()) return false;
    std::ofstream out(destPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;

    in.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    std::vector<char> buf(1024 * 1024); // 1 MB buffer
    std::uint64_t remaining = size;
    while (remaining > 0) {
        const auto chunk = static_cast<std::streamsize>(remaining < buf.size() ? remaining : buf.size());
        in.read(buf.data(), chunk);
        const auto got = in.gcount();
        if (got <= 0) return false;
        out.write(buf.data(), got);
        if (!out) return false;
        remaining -= static_cast<std::uint64_t>(got);
    }
    return true;
}

bool runHiddenAndWait(std::wstring cmdLine, DWORD& exitCode) {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmdLine.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return false;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool extractZipHidden(const fs::path& zipPath, const fs::path& destDir) {
    std::error_code ec;
    fs::create_directories(destDir, ec);

    // Prefer Windows built-in tar.exe (fast, native, Win10 1803+ / Win11)
    wchar_t sysDir[MAX_PATH]{};
    GetSystemDirectoryW(sysDir, MAX_PATH);
    const fs::path tarExe = fs::path(sysDir) / L"tar.exe";
    DWORD code = 1;
    if (fs::exists(tarExe, ec)) {
        std::wstring cmd = L"\"" + tarExe.wstring() + L"\" -xf \"" + zipPath.wstring() +
                           L"\" -C \"" + destDir.wstring() + L"\"";
        if (runHiddenAndWait(std::move(cmd), code) && code == 0) {
            return true;
        }
    }

    // Fallback: PowerShell Expand-Archive (also completely hidden)
    auto psSingleQuote = [](const std::wstring& s) {
        std::wstring out;
        out.reserve(s.size() + 8);
        for (wchar_t c : s) {
            out.push_back(c);
            if (c == L'\'') out.push_back(L'\'');
        }
        return out;
    };
    const std::wstring zipPs = psSingleQuote(zipPath.wstring());
    const std::wstring destPs = psSingleQuote(destDir.wstring());
    std::wstring psCmd = L"powershell.exe -NoProfile -NonInteractive -WindowStyle Hidden -Command "
                         L"\"Expand-Archive -LiteralPath '" + zipPs +
                         L"' -DestinationPath '" + destPs + L"' -Force\"";
    return runHiddenAndWait(std::move(psCmd), code) && code == 0;
}

void pumpUi() {
    MSG m{};
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
}

void setStatus(const wchar_t* text, int pos = -1) {
    if (gStatusLabel) SetWindowTextW(gStatusLabel, text);
    if (gProgress && pos >= 0) SendMessageW(gProgress, PBM_SETPOS, pos, 0);
    pumpUi();
}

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
    if (!gExplicitDir.empty()) return gExplicitDir;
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

fs::path currentExePath() {
    wchar_t buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return fs::path(buf);
}

void performUninstall() {
    const std::wstring dirStr = readRegString(HKEY_CURRENT_USER, kInstallRegKey, L"InstallDir");
    const fs::path selfExe = currentExePath();
    const fs::path installDir = dirStr.empty() ? selfExe.parent_path() : fs::path(dirStr);

    std::error_code ec;
    fs::remove(getKnownFolder(FOLDERID_Desktop) / L"Zero Deaths.lnk", ec);
    fs::remove(getKnownFolder(FOLDERID_Programs) / L"Zero Deaths.lnk", ec);
    const fs::path tb = getKnownFolder(FOLDERID_RoamingAppData) /
                        L"Microsoft\\Internet Explorer\\Quick Launch\\User Pinned\\TaskBar\\Zero Deaths.lnk";
    fs::remove(tb, ec);

    // Remove optional Explorer context-menu entries (HKCU — zero admin needed)
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\Directory\\shell\\ZeroDeaths");
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\*\\shell\\ZeroDeaths");

    // Remove Uninstall entry ONLY — intentionally preserve License & Secrets keys!
    RegDeleteKeyW(HKEY_CURRENT_USER, kUninstallRegKey);
    HKEY h = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kInstallRegKey, 0, KEY_SET_VALUE, &h) == ERROR_SUCCESS) {
        RegDeleteValueW(h, L"InstallDir");
        RegDeleteValueW(h, L"Version");
        RegCloseKey(h);
    }

    if (fs::is_directory(installDir, ec)) {
        for (const auto& entry : fs::directory_iterator(installDir, ec)) {
            if (entry.path().filename() == L"ZeroDeaths-Uninstall.exe") continue;
            fs::remove_all(entry.path(), ec);
        }
    }

    // Remove ZeroDeaths-Uninstall.exe and empty install folder after exit
    const std::wstring cmd = L"/c ping -n 2 127.0.0.1 >nul & del /f /q \"" +
                             selfExe.wstring() + L"\" & rmdir \"" + installDir.wstring() + L"\"";
    ShellExecuteW(nullptr, L"open", L"cmd.exe", cmd.c_str(), nullptr, SW_HIDE);

    if (!gSilentMode) {
        MessageBoxW(nullptr,
                    L"Zero Deaths has been uninstalled.\n\nNote: Encrypted license and API key vault entries were preserved.",
                    L"Zero Deaths Uninstall", MB_OK | MB_ICONINFORMATION);
    }
}

bool pathEqualsCaseInsensitive(const fs::path& a, const fs::path& b) {
    std::wstring sa = a.lexically_normal().wstring();
    std::wstring sb = b.lexically_normal().wstring();
    for (auto& ch : sa) { if (ch == L'/') ch = L'\\'; ch = static_cast<wchar_t>(towlower(ch)); }
    for (auto& ch : sb) { if (ch == L'/') ch = L'\\'; ch = static_cast<wchar_t>(towlower(ch)); }
    return sa == sb;
}

void cleanupOldRenamedFiles(const fs::path& dir) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return;
    for (const auto& entry : fs::recursive_directory_iterator(dir, ec)) {
        if (entry.is_regular_file(ec) && entry.path().extension() == L".zd_old") {
            fs::remove(entry.path(), ec);
        }
    }
}

void waitForAppProcessesToExit(const fs::path& destDir, DWORD graceMs = 4000, DWORD totalMs = 12000) {
    const DWORD selfPid = GetCurrentProcessId();
    const DWORD startTick = GetTickCount();
    const wchar_t* kNames[] = {L"zerodeaths.exe", L"zd-ai.exe", L"zd-resolve.exe"};

    auto findTargets = [&]() -> std::vector<DWORD> {
        std::vector<DWORD> pids;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE) return pids;
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe)) {
            do {
                if (pe.th32ProcessID == selfPid) continue;
                std::wstring name = pe.szExeFile;
                for (auto& c : name) c = static_cast<wchar_t>(towlower(c));
                bool matchName = false;
                for (const wchar_t* n : kNames) {
                    if (name == n) { matchName = true; break; }
                }
                if (!matchName) continue;
                HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
                if (!h) continue;
                wchar_t imgPath[MAX_PATH]{};
                DWORD len = MAX_PATH;
                if (QueryFullProcessImageNameW(h, 0, imgPath, &len)) {
                    const fs::path p(imgPath);
                    if (pathEqualsCaseInsensitive(p.parent_path(), destDir)) {
                        pids.push_back(pe.th32ProcessID);
                    }
                }
                CloseHandle(h);
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
        return pids;
    };

    bool forcedKill = false;
    while (GetTickCount() - startTick < totalMs) {
        auto pids = findTargets();
        if (pids.empty()) return;
        if (!forcedKill && (GetTickCount() - startTick >= graceMs)) {
            forcedKill = true;
            for (DWORD pid : pids) {
                HANDLE h = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
                if (h) {
                    TerminateProcess(h, 0);
                    WaitForSingleObject(h, 3000);
                    CloseHandle(h);
                }
            }
        } else {
            pumpUi();
            Sleep(150);
        }
    }
}

bool copyFileReplacingLocked(const fs::path& src, const fs::path& dst) {
    std::error_code ec;
    fs::create_directories(dst.parent_path(), ec);
    for (int attempt = 0; attempt < 5; ++attempt) {
        if (CopyFileW(src.c_str(), dst.c_str(), FALSE)) return true;
        // Rename-aside works on Windows even when an EXE is still memory-mapped!
        const fs::path backup = dst.wstring() + L".zd_old";
        DeleteFileW(backup.c_str());
        if (MoveFileExW(dst.c_str(), backup.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            if (CopyFileW(src.c_str(), dst.c_str(), FALSE)) return true;
            // Restore backup if copy unexpectedly failed
            MoveFileExW(backup.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING);
        }
        Sleep(200);
    }
    return false;
}

bool copyTreeReplacingLocked(const fs::path& srcRoot, const fs::path& dstRoot, std::wstring& failedFile) {
    std::error_code ec;
    fs::create_directories(dstRoot, ec);
    for (const auto& entry : fs::recursive_directory_iterator(srcRoot, ec)) {
        const auto rel = fs::relative(entry.path(), srcRoot, ec);
        if (ec) continue;
        const fs::path target = dstRoot / rel;
        if (entry.is_directory(ec)) {
            fs::create_directories(target, ec);
        } else if (entry.is_regular_file(ec)) {
            if (!copyFileReplacingLocked(entry.path(), target)) {
                failedFile = rel.wstring();
                return false;
            }
        }
    }
    return true;
}

bool performInstall(const fs::path& destDir, bool mkDesktop, bool mkStartMenu, bool pinTaskbar, bool launchAfter,
                    bool addContextMenu = false) {
    const fs::path selfExe = currentExePath();
    const fs::path srcDir = selfExe.parent_path();
    std::error_code ec;
    fs::create_directories(destDir, ec);

    // Ensure running ZeroDeaths.exe / sidecars from destDir exit before replacing binaries
    setStatus(L"Waiting for Zero Deaths to close...", 8);
    waitForAppProcessesToExit(destDir, gUpdateMode ? 3500 : 1500, 12000);
    cleanupOldRenamedFiles(destDir);

    const SfxInfo sfx = probeSfxFooter(selfExe);
    if (sfx.found) {
        setStatus(L"Extracting embedded Zero Deaths payload...", 15);
        wchar_t tempDir[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tempDir);
        const std::wstring pidStr = std::to_wstring(GetCurrentProcessId());
        const fs::path tempZip = fs::path(tempDir) / (L"ZeroDeaths-sfx-" + pidStr + L".zip");
        const fs::path stageDir = fs::path(tempDir) / (L"ZeroDeaths-stage-" + pidStr);
        fs::remove_all(stageDir, ec);
        if (!extractRangeToFile(selfExe, sfx.payloadOffset, sfx.payloadSize, tempZip)) {
            if (!gSilentMode) {
                MessageBoxW(nullptr, L"Failed to unpack embedded installer payload.",
                            L"Zero Deaths Setup Error", MB_OK | MB_ICONERROR);
            }
            fs::remove(tempZip, ec);
            return false;
        }
        setStatus(L"Unpacking files...", 38);
        const bool extracted = extractZipHidden(tempZip, stageDir);
        fs::remove(tempZip, ec);
        if (!extracted || !fs::exists(stageDir / L"ZeroDeaths.exe", ec)) {
            fs::remove_all(stageDir, ec);
            if (!gSilentMode) {
                MessageBoxW(nullptr, L"Failed to extract Zero Deaths archive to staging folder.",
                            L"Zero Deaths Setup Error", MB_OK | MB_ICONERROR);
            }
            return false;
        }
        setStatus(L"Installing files to destination...", 56);
        std::wstring failedRel;
        const bool copied = copyTreeReplacingLocked(stageDir, destDir, failedRel);
        fs::remove_all(stageDir, ec);
        if (!copied) {
            if (!gSilentMode) {
                const std::wstring msg = L"Failed to overwrite: " + failedRel +
                                         L"\n\nClose Zero Deaths completely and retry.";
                MessageBoxW(nullptr, msg.c_str(), L"Zero Deaths Setup Error", MB_OK | MB_ICONERROR);
            }
            return false;
        }
    } else if (fs::is_directory(srcDir / L"payload", ec)) {
        setStatus(L"Copying Zero Deaths payload files...", 35);
        const fs::path payloadRoot = srcDir / L"payload";
        for (const auto& entry : fs::recursive_directory_iterator(payloadRoot, ec)) {
            const auto rel = fs::relative(entry.path(), payloadRoot, ec);
            if (ec) continue;
            const fs::path target = destDir / rel;
            if (entry.is_directory(ec)) {
                fs::create_directories(target, ec);
            } else if (entry.is_regular_file(ec)) {
                fs::create_directories(target.parent_path(), ec);
                fs::copy_file(entry.path(), target, fs::copy_options::overwrite_existing, ec);
            }
        }
    } else {
        if (!gSilentMode) {
            MessageBoxW(nullptr,
                        L"No embedded payload found in this installer executable.\n\n"
                        L"Please download the official ZeroDeaths-Setup-win-x64.exe release build.",
                        L"Zero Deaths Setup Error", MB_OK | MB_ICONERROR);
        }
        return false;
    }

    setStatus(L"Registering uninstaller & shortcuts...", 78);

    // Write tiny stripped uninstaller (stub bytes only — avoids duplicating 30 MB payload!)
    const fs::path uninstallExe = destDir / L"ZeroDeaths-Uninstall.exe";
    if (sfx.found) {
        extractRangeToFile(selfExe, 0, sfx.payloadOffset, uninstallExe);
    } else {
        fs::copy_file(selfExe, uninstallExe, fs::copy_options::overwrite_existing, ec);
    }

    const fs::path appExe = destDir / L"ZeroDeaths.exe";
    if (!fs::exists(appExe, ec)) {
        if (!gSilentMode) {
            MessageBoxW(nullptr, L"Installation finished but ZeroDeaths.exe was not found in the destination folder.",
                        L"Zero Deaths Setup Error", MB_OK | MB_ICONERROR);
        }
        return false;
    }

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
        const fs::path tb = getKnownFolder(FOLDERID_RoamingAppData) /
                            L"Microsoft\\Internet Explorer\\Quick Launch\\User Pinned\\TaskBar\\Zero Deaths.lnk";
        createShortcut(tb, appExe, destDir, L"Zero Deaths C/C++ IDE");
    }
    if (addContextMenu) {
        const std::wstring dirKey = L"Software\\Classes\\Directory\\shell\\ZeroDeaths";
        const std::wstring fileKey = L"Software\\Classes\\*\\shell\\ZeroDeaths";
        writeRegString(HKEY_CURRENT_USER, dirKey.c_str(), L"", L"Open with Zero Deaths");
        writeRegString(HKEY_CURRENT_USER, dirKey.c_str(), L"Icon", appExe.wstring());
        writeRegString(HKEY_CURRENT_USER, (dirKey + L"\\command").c_str(), L"", L"\"" + appExe.wstring() + L"\" \"%V\"");
        writeRegString(HKEY_CURRENT_USER, fileKey.c_str(), L"", L"Open with Zero Deaths");
        writeRegString(HKEY_CURRENT_USER, fileKey.c_str(), L"Icon", appExe.wstring());
        writeRegString(HKEY_CURRENT_USER, (fileKey + L"\\command").c_str(), L"", L"\"" + appExe.wstring() + L"\" \"%1\"");
    }

    setStatus(L"Installation complete!", 100);

    if (!gCleanupPath.empty()) {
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

        const std::wstring title = std::wstring(L"ZERO DEATHS  —  SETUP v") + kAppVersion;
        HWND hTitle = CreateWindowW(L"STATIC", title.c_str(),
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

        gChkTaskbar = CreateWindowW(L"BUTTON", L"Pin to Taskbar (best-effort; Win11 may require manual pin)",
                                    WS_VISIBLE | WS_CHILD | BS_AUTOCHECKBOX, 24, 180, 440, 22, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(gChkTaskbar, BM_SETCHECK, BST_UNCHECKED, 0);
        SendMessageW(gChkTaskbar, WM_SETFONT, reinterpret_cast<WPARAM>(gBodyFont), TRUE);

        gChkContextMenu = CreateWindowW(L"BUTTON", L"Add \"Open with Zero Deaths\" to Explorer context menu",
                                        WS_VISIBLE | WS_CHILD | BS_AUTOCHECKBOX, 24, 206, 440, 22, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(gChkContextMenu, BM_SETCHECK, BST_UNCHECKED, 0);
        SendMessageW(gChkContextMenu, WM_SETFONT, reinterpret_cast<WPARAM>(gBodyFont), TRUE);

        gChkLaunch = CreateWindowW(L"BUTTON", L"Launch Zero Deaths after installation",
                                   WS_VISIBLE | WS_CHILD | BS_AUTOCHECKBOX, 24, 232, 340, 22, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(gChkLaunch, BM_SETCHECK, BST_CHECKED, 0);
        SendMessageW(gChkLaunch, WM_SETFONT, reinterpret_cast<WPARAM>(gBodyFont), TRUE);

        gProgress = CreateWindowExW(0, PROGRESS_CLASSW, nullptr, WS_VISIBLE | WS_CHILD,
                                    24, 270, 490, 16, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(gProgress, PBM_SETRANGE, 0, MAKELPARAM(0, 100));

        gStatusLabel = CreateWindowW(L"STATIC", L"Ready to install. License keys survive reinstalls/updates.",
                                     WS_VISIBLE | WS_CHILD, 24, 294, 490, 22, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(gStatusLabel, WM_SETFONT, reinterpret_cast<WPARAM>(gBodyFont), TRUE);

        gInstallBtn = CreateWindowW(L"BUTTON", gUpdateMode ? L"Update Now" : L"Install Zero Deaths",
                                    WS_VISIBLE | WS_CHILD | BS_DEFPUSHBUTTON, 324, 326, 190, 34,
                                    hwnd, reinterpret_cast<HMENU>(102), nullptr, nullptr);
        SendMessageW(gInstallBtn, WM_SETFONT, reinterpret_cast<WPARAM>(gBodyFont), TRUE);

        HWND hCancel = CreateWindowW(L"BUTTON", L"Cancel",
                                     WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON, 220, 326, 92, 34,
                                     hwnd, reinterpret_cast<HMENU>(103), nullptr, nullptr);
        SendMessageW(hCancel, WM_SETFONT, reinterpret_cast<WPARAM>(gBodyFont), TRUE);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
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
            const bool ctx  = (SendMessageW(gChkContextMenu, BM_GETCHECK, 0, 0) == BST_CHECKED);
            const bool laun = (SendMessageW(gChkLaunch, BM_GETCHECK, 0, 0) == BST_CHECKED);
            EnableWindow(gInstallBtn, FALSE);
            performInstall(dirBuf, desk, sm, tb, laun, ctx);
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
    bool noLaunch = false;
    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i];
        if (a == L"/SILENT" || a == L"--silent") gSilentMode = true;
        else if (a == L"/UPDATE" || a == L"--update") gUpdateMode = true;
        else if (a == L"/UNINSTALL" || a == L"--uninstall") gUninstallMode = true;
        else if (a == L"/NOLAUNCH" || a == L"--nolaunch") noLaunch = true;
        else if ((a == L"/CLEANUP" || a == L"--cleanup") && i + 1 < argc) gCleanupPath = argv[++i];
        else if ((a == L"/DIR" || a == L"--dir") && i + 1 < argc) gExplicitDir = argv[++i];
    }
    if (argv) LocalFree(argv);

    if (gUninstallMode) {
        performUninstall();
        CoUninitialize();
        return 0;
    }
    if (gSilentMode || gUpdateMode) {
        const bool ok = performInstall(defaultInstallDir(), !noLaunch, !noLaunch, false, !noLaunch);
        CoUninitialize();
        return ok ? 0 : 1;
    }

    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = L"ZeroDeathsSetupWnd";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    wc.hbrBackground = CreateSolidBrush(kBgAbyss);
    RegisterClassW(&wc);

    const int w = 552, h = 420;
    const int sx = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    const int sy = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;
    const std::wstring windowTitle = std::wstring(L"Zero Deaths Setup v") + kAppVersion;
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, windowTitle.c_str(),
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
