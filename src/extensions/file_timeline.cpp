// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#include "extensions/file_timeline.hpp"

#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace zd::extensions {

namespace {

std::string runGitQuiet(const std::filesystem::path& cwd,
                        const std::string& gitExe,
                        const std::string& relPath) {
#ifdef _WIN32
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE r = nullptr, w = nullptr;
    if (!CreatePipe(&r, &w, &sa, 0)) return {};
    SetHandleInformation(r, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = w;
    si.hStdError = w;
    si.hStdInput = nullptr;

    PROCESS_INFORMATION pi{};
    std::string cmd = "\"" + gitExe + "\" log -n 25 --pretty=format:%h%x1f%an%x1f%as%x1f%s -- \"" + relPath + "\"";
    const BOOL ok = CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW, nullptr,
                                   cwd.empty() ? nullptr : cwd.string().c_str(), &si, &pi);
    CloseHandle(w);
    if (!ok) {
        CloseHandle(r);
        return {};
    }
    std::string out;
    char buf[2048];
    DWORD n = 0;
    while (ReadFile(r, buf, sizeof(buf), &n, nullptr) && n > 0) {
        out.append(buf, n);
    }
    WaitForSingleObject(pi.hProcess, 4000);
    CloseHandle(r);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return out;
#else
    (void)cwd; (void)gitExe; (void)relPath;
    return {};
#endif
}

} // namespace

void FileTimeline::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Git Blame & File Timeline";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"vcs.read"};
    m.requiresExtensions = {{"zd.vcs.jj", "", true, true}};
    m.provides = {"ui.timeline"};
    m.ownsTargets = {"file_timeline_panel"};
    m.priority = 47;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.timeline";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "TIMELINE_READY";
        ev.title = "File Timeline loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

std::vector<FileTimelineEntry> FileTimeline::parseGitLogOutput(const std::string& raw) {
    std::vector<FileTimelineEntry> out;
    std::istringstream iss(raw);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        const std::size_t p1 = line.find('\x1f');
        if (p1 == std::string::npos) continue;
        const std::size_t p2 = line.find('\x1f', p1 + 1);
        if (p2 == std::string::npos) continue;
        const std::size_t p3 = line.find('\x1f', p2 + 1);
        if (p3 == std::string::npos) continue;
        out.push_back({
            line.substr(0, p1),
            line.substr(p1 + 1, p2 - p1 - 1),
            line.substr(p2 + 1, p3 - p2 - 1),
            line.substr(p3 + 1),
        });
    }
    return out;
}

std::vector<FileTimelineEntry> FileTimeline::loadHistory(const std::filesystem::path& repoRoot,
                                                         const std::filesystem::path& filePath,
                                                         const std::string& gitExe,
                                                         zd::resolver::OperationCoordinator& coordinator,
                                                         zd::events::EventHub* pulse) const {
    if (repoRoot.empty() || filePath.empty() || gitExe.empty()) return {};
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return {};

    std::error_code ec;
    const std::string rel = std::filesystem::relative(filePath, repoRoot, ec).generic_string();
    const std::string raw = runGitQuiet(repoRoot, gitExe, ec ? filePath.filename().string() : rel);
    coordinator.release(lease);

    auto entries = parseGitLogOutput(raw);
    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.timeline";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "TIMELINE_LOADED";
        ev.title = "Timeline: " + std::to_string(entries.size()) + " commit(s) for " + filePath.filename().string();
        ev.dedupKey = "ext.timeline.load";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return entries;
}

} // namespace zd::extensions
