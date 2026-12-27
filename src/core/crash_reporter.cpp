// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "core/crash_reporter.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <regex>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dbghelp.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace zd::core {

namespace {

std::string gCrashDirStr;
std::string gAppVersion = ZD_APP_VERSION;

std::string utcTimestampCompact() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tmBuf{};
#ifdef _WIN32
    gmtime_s(&tmBuf, &tt);
#else
    gmtime_r(&tt, &tmBuf);
#endif
    char buf[32]{};
    std::strftime(buf, sizeof(buf), "%Y%m%d_%H%M%SZ", &tmBuf);
    return buf;
}

std::string readTextLimited(const std::filesystem::path& p, std::size_t maxBytes = 256 * 1024) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::string out(maxBytes, '\0');
    in.read(out.data(), static_cast<std::streamsize>(maxBytes));
    out.resize(static_cast<std::size_t>(in.gcount()));
    return out;
}

bool writeTextFile(const std::filesystem::path& p, const std::string& content) {
    std::error_code ec;
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    return out.good();
}

#ifdef _WIN32
using MiniDumpWriteDumpFn = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE,
                                          PMINIDUMP_EXCEPTION_INFORMATION,
                                          PMINIDUMP_USER_STREAM_INFORMATION,
                                          PMINIDUMP_CALLBACK_INFORMATION);

LONG WINAPI zdUnhandledExceptionFilter(EXCEPTION_POINTERS* exInfo) {
    if (gCrashDirStr.empty()) return EXCEPTION_EXECUTE_HANDLER;
    // Keep the filter close to async-safe: plain Win32 file I/O, no heap-heavy iostreams.
    const std::string stamp = utcTimestampCompact();
    const std::wstring txtPath = std::filesystem::path(gCrashDirStr).wstring() + L"\\crash_" +
                                 std::wstring(stamp.begin(), stamp.end()) + L".txt";
    char line[512]{};
    int n = 0;
    if (exInfo && exInfo->ExceptionRecord) {
        n = std::snprintf(line, sizeof(line),
                          "Zero Deaths Crash Report\r\nTimestamp (UTC): %s\r\n"
                          "Exception Code: 0x%08lX\r\nException Addr: %p\r\n",
                          stamp.c_str(),
                          static_cast<unsigned long>(exInfo->ExceptionRecord->ExceptionCode),
                          exInfo->ExceptionRecord->ExceptionAddress);
    } else {
        n = std::snprintf(line, sizeof(line),
                          "Zero Deaths Crash Report\r\nTimestamp (UTC): %s\r\n", stamp.c_str());
    }
    if (n > 0) {
        HANDLE hTxt = CreateFileW(txtPath.c_str(), GENERIC_WRITE, 0, nullptr,
                                  CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hTxt != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(hTxt, line, static_cast<DWORD>(std::min<int>(n, sizeof(line) - 1)), &written, nullptr);
            CloseHandle(hTxt);
        }
    }

    // Dynamically load dbghelp.dll to avoid hard link dependency
    if (HMODULE hDbg = LoadLibraryA("dbghelp.dll")) {
        auto fn = reinterpret_cast<MiniDumpWriteDumpFn>(GetProcAddress(hDbg, "MiniDumpWriteDump"));
        if (fn) {
            const std::wstring dmpPath = std::filesystem::path(gCrashDirStr).wstring() + L"\\crash_" +
                                         std::wstring(stamp.begin(), stamp.end()) + L".dmp";
            HANDLE hFile = CreateFileW(dmpPath.c_str(), GENERIC_WRITE, 0, nullptr,
                                       CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hFile != INVALID_HANDLE_VALUE) {
                MINIDUMP_EXCEPTION_INFORMATION mei{};
                mei.ThreadId = GetCurrentThreadId();
                mei.ExceptionPointers = exInfo;
                mei.ClientPointers = FALSE;
                fn(GetCurrentProcess(), GetCurrentProcessId(), hFile,
                   MiniDumpNormal, exInfo ? &mei : nullptr, nullptr, nullptr);
                CloseHandle(hFile);
            }
        }
        FreeLibrary(hDbg);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}
#else
void zdPosixSignalHandler(int sig) {
    if (!gCrashDirStr.empty()) {
        // Async-signal-safe path: open/write/close with stack buffers only.
        const std::string path = gCrashDirStr + "/crash_signal.txt";
        char msg[96];
        const int n = std::snprintf(msg, sizeof(msg), "Zero Deaths fatal signal: %d\n", sig);
        const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0 && n > 0) {
            (void)::write(fd, msg, static_cast<std::size_t>(std::min<int>(n, sizeof(msg) - 1)));
            ::close(fd);
        }
    }
    std::signal(sig, SIG_DFL);
    std::raise(sig);
}
#endif

} // namespace

std::filesystem::path CrashReporter::defaultCrashDir() {
#ifdef _WIN32
    if (const char* local = std::getenv("LOCALAPPDATA")) {
        if (*local) return std::filesystem::path(local) / "ZeroDeaths" / "crashes";
    }
#else
    if (const char* home = std::getenv("HOME")) {
        if (*home) return std::filesystem::path(home) / ".local" / "share" / "ZeroDeaths" / "crashes";
    }
#endif
    return std::filesystem::temp_directory_path() / "ZeroDeaths" / "crashes";
}

void CrashReporter::install(const std::filesystem::path& crashDir) {
    std::error_code ec;
    std::filesystem::create_directories(crashDir, ec);
    gCrashDirStr = crashDir.string();
#ifdef _WIN32
    SetUnhandledExceptionFilter(zdUnhandledExceptionFilter);
#else
    std::signal(SIGSEGV, zdPosixSignalHandler);
    std::signal(SIGABRT, zdPosixSignalHandler);
    std::signal(SIGFPE, zdPosixSignalHandler);
    std::signal(SIGILL, zdPosixSignalHandler);
#endif
}

std::string CrashReporter::redactSensitiveText(const std::string& input) {
    std::string out = input;
    try {
        // Redact JSON key/value fields matching common secret names
        static const std::regex kJsonSecretRe(
            R"re(("?(?:api[_-]?key|password|passwd|secret|token|authorization|bearer|license[_-]?key|access[_-]?token|client[_-]?secret)"?\s*[:=]\s*")([^"]*)("))re",
            std::regex_constants::icase);
        out = std::regex_replace(out, kJsonSecretRe, "$1[REDACTED]$3");

        // Redact unquoted key=value / header-style secrets (Authorization, x-api-key, etc.)
        static const std::regex kKvSecretRe(
            R"re(((?:api[_-]?key|x[_-]api[_-]key|authorization|password|passwd|secret|token|license[_-]?key)\s*[:=]\s*(?:bearer\s+)?)([^\s&;,"']+))re",
            std::regex_constants::icase);
        out = std::regex_replace(out, kKvSecretRe, "$1[REDACTED]");

        // Redact Zero Deaths paid license prefixes
        static const std::regex kLicenseRe(
            R"re(\b(?:ADM|DEV|USER)-[A-Za-z0-9]{4}-[A-Za-z0-9]{4}-[A-Za-z0-9]{4}\b)re",
            std::regex_constants::icase);
        out = std::regex_replace(out, kLicenseRe, "[LICENSE-REDACTED]");

        // Redact common bearer/API key shapes (sk-..., ghp_..., AIza...)
        static const std::regex kTokenPrefixRe(
            R"re(\b(?:sk-[A-Za-z0-9_-]{16,}|ghp_[A-Za-z0-9]{20,}|gho_[A-Za-z0-9]{20,}|AIza[0-9A-Za-z_-]{20,})\b)re");
        out = std::regex_replace(out, kTokenPrefixRe, "[TOKEN-REDACTED]");
    } catch (...) {
        // Fallback: return unchanged only if regex fails unexpectedly
    }
    return out;
}

std::vector<std::filesystem::path> CrashReporter::listCrashReports(const std::filesystem::path& crashDir) {
    std::vector<std::filesystem::path> reports;
    std::error_code ec;
    if (!std::filesystem::is_directory(crashDir, ec)) return reports;
    for (const auto& entry : std::filesystem::directory_iterator(crashDir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const std::string ext = entry.path().extension().string();
        if (ext == ".txt" || ext == ".dmp") reports.push_back(entry.path());
    }
    std::sort(reports.begin(), reports.end(), [](const auto& a, const auto& b) {
        return a.filename().string() > b.filename().string();
    });
    return reports;
}

DiagnosticsBundleResult CrashReporter::exportDiagnosticsBundle(
    const std::filesystem::path& outDir,
    const std::filesystem::path& workspaceRoot,
    const std::vector<std::string>& recentLogs,
    const std::string& appVersion) {
    DiagnosticsBundleResult res;
    res.outputDir = outDir;
    gAppVersion = appVersion;
    std::error_code ec;
    std::filesystem::create_directories(outDir, ec);
    if (ec) {
        res.error = "Failed to create diagnostics output directory: " + ec.message();
        return res;
    }

    // 1. System summary
    std::ostringstream sys;
    sys << "Zero Deaths Diagnostics Bundle\n"
        << "Version: " << appVersion << "\n"
        << "Generated (UTC): " << utcTimestampCompact() << "\n"
#ifdef _WIN32
        << "Platform: Windows\n"
#elif defined(__APPLE__)
        << "Platform: macOS\n"
#else
        << "Platform: Linux/POSIX\n"
#endif
        << "Workspace: " << (workspaceRoot.empty() ? "(none)" : workspaceRoot.string()) << "\n"
        << "Crash Reports Found: " << listCrashReports().size() << "\n";
    if (writeTextFile(outDir / "system_info.txt", redactSensitiveText(sys.str()))) {
        res.filesWritten.push_back("system_info.txt");
    }

    // 2. Redacted recent logs
    if (!recentLogs.empty()) {
        std::ostringstream ls;
        for (const auto& line : recentLogs) {
            ls << redactSensitiveText(line) << "\n";
        }
        if (writeTextFile(outDir / "recent_logs.txt", ls.str())) {
            res.filesWritten.push_back("recent_logs.txt");
        }
    }

    // 3. Workspace Pulse events journal (redacted, capped)
    if (!workspaceRoot.empty()) {
        const auto evPath = workspaceRoot / ".zerodeaths" / "events.jsonl";
        if (std::filesystem::is_regular_file(evPath, ec)) {
            if (writeTextFile(outDir / "events_redacted.jsonl", redactSensitiveText(readTextLimited(evPath)))) {
                res.filesWritten.push_back("events_redacted.jsonl");
            }
        }
        const auto statePath = workspaceRoot / ".zerodeaths" / "state.json";
        if (std::filesystem::is_regular_file(statePath, ec)) {
            if (writeTextFile(outDir / "state_redacted.json", redactSensitiveText(readTextLimited(statePath)))) {
                res.filesWritten.push_back("state_redacted.json");
            }
        }
    }

    // 4. Copy latest crash summaries (.txt only — keeps bundle lightweight)
    const auto crashes = listCrashReports();
    int copied = 0;
    for (const auto& c : crashes) {
        if (c.extension() == ".txt" && copied < 5) {
            const auto targetName = "crash_" + c.filename().string();
            if (writeTextFile(outDir / targetName, redactSensitiveText(readTextLimited(c, 64 * 1024)))) {
                res.filesWritten.push_back(targetName);
                ++copied;
            }
        }
    }

    res.ok = !res.filesWritten.empty();
    if (!res.ok) res.error = "No diagnostic files could be written.";
    return res;
}

} // namespace zd::core
