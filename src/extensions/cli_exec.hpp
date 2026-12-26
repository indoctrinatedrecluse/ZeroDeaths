// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace zd::extensions::detail {

struct CliOutput {
    bool started = false;
    int exitCode = -1;
    std::string stdoutText;
    std::string stderrText;
};

inline std::string quoteCliArg(const std::string& arg) {
    if (arg.find_first_of(" \t\"") == std::string::npos) return arg;
    std::string out = "\"";
    for (char c : arg) {
        if (c == '"') out += "\\\"";
        else out.push_back(c);
    }
    out.push_back('"');
    return out;
}

inline std::string trimCli(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t')) {
        s.pop_back();
    }
    std::size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) {
        ++i;
    }
    return s.substr(i);
}

inline CliOutput runCliQuiet(const std::filesystem::path& cwd,
                             const std::string& exe,
                             const std::vector<std::string>& args,
                             unsigned long timeoutMs = 20000) {
    CliOutput res;
    if (exe.empty()) {
        res.stderrText = "Executable path is empty.";
        return res;
    }
#ifdef _WIN32
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE outR = nullptr, outW = nullptr;
    HANDLE errR = nullptr, errW = nullptr;
    if (!CreatePipe(&outR, &outW, &sa, 0)) {
        res.stderrText = "Failed to create stdout pipe.";
        return res;
    }
    if (!CreatePipe(&errR, &errW, &sa, 0)) {
        CloseHandle(outR);
        CloseHandle(outW);
        res.stderrText = "Failed to create stderr pipe.";
        return res;
    }
    SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(errR, HANDLE_FLAG_INHERIT, 0);

    std::string cmd = quoteCliArg(exe);
    for (const auto& a : args) {
        cmd.push_back(' ');
        cmd += quoteCliArg(a);
    }

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = outW;
    si.hStdError = errW;
    si.hStdInput = nullptr;

    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW, nullptr,
                                   cwd.empty() ? nullptr : cwd.string().c_str(),
                                   &si, &pi);
    CloseHandle(outW);
    CloseHandle(errW);
    if (!ok) {
        CloseHandle(outR);
        CloseHandle(errR);
        res.stderrText = "Failed to spawn process: " + exe;
        return res;
    }
    res.started = true;

    auto drainPipe = [](HANDLE h, std::string& dst) {
        DWORD avail = 0;
        char buf[4096];
        while (PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            DWORD n = 0;
            const DWORD want = std::min<DWORD>(avail, sizeof(buf));
            if (!ReadFile(h, buf, want, &n, nullptr) || n == 0) break;
            dst.append(buf, n);
        }
    };

    const DWORD startTick = GetTickCount();
    while (true) {
        drainPipe(outR, res.stdoutText);
        drainPipe(errR, res.stderrText);
        if (WaitForSingleObject(pi.hProcess, 35) == WAIT_OBJECT_0) break;
        if (GetTickCount() - startTick > timeoutMs) {
            TerminateProcess(pi.hProcess, 1);
            res.stderrText = "Process timed out.";
            break;
        }
    }
    drainPipe(outR, res.stdoutText);
    drainPipe(errR, res.stderrText);

    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    res.exitCode = static_cast<int>(code);

    CloseHandle(outR);
    CloseHandle(errR);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
#else
    (void)cwd; (void)args; (void)timeoutMs;
    res.stderrText = "CLI runner not implemented on this platform yet.";
#endif
    return res;
}

} // namespace zd::extensions::detail
