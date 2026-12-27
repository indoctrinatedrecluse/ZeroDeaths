// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "util/win_proc.hpp"

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions::detail {

struct CliOutput {
    bool started = false;
    int exitCode = -1;
    std::string stdoutText;
    std::string stderrText;
};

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
    const auto out = zd::util::runProcessCapture(exe, args, cwd, timeoutMs);
    res.started = out.started;
    res.exitCode = out.exitCode;
    res.stdoutText = out.stdoutText;
    res.stderrText = out.stderrText;
#else
    (void)cwd; (void)args; (void)timeoutMs;
    res.stderrText = "CLI runner not implemented on this platform yet.";
#endif
    return res;
}

} // namespace zd::extensions::detail
