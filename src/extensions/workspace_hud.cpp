// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/workspace_hud.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>
#endif

namespace zd::extensions {

namespace {

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::uint64_t countLinesFast(const std::filesystem::path& p, std::uint64_t fileSize) {
    if (fileSize > 2 * 1024 * 1024) return 0; // skip giant binaries/generated blobs
    std::ifstream in(p, std::ios::binary);
    if (!in) return 0;
    std::uint64_t lines = 0;
    char buf[8192];
    while (in.read(buf, sizeof(buf)) || in.gcount() > 0) {
        const std::streamsize n = in.gcount();
        for (std::streamsize i = 0; i < n; ++i) {
            if (buf[i] == '\n') ++lines;
        }
    }
    return lines + 1;
}

} // namespace

void WorkspaceHud::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Workspace Disk, LOC & Process HUD";
    m.version = "1.0.0";
    m.kind = ExtensionKind::Analyzer;
    m.capabilities = {"workspace.read"};
    m.provides = {"ui.perf_hud"};
    m.ownsTargets = {"workspace_hud_panel"};
    m.priority = 55;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.workspace_hud";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "WORKSPACE_HUD_READY";
        ev.title = "Workspace Disk & Process HUD loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

std::string WorkspaceHud::classifyLanguage(const std::filesystem::path& p) {
    const std::string ext = toLower(p.extension().string());
    if (ext == ".cpp" || ext == ".cc" || ext == ".cxx" || ext == ".hpp" || ext == ".hh" || ext == ".hxx") return "C++";
    if (ext == ".c" || ext == ".h") return "C / Header";
    if (ext == ".rs") return "Rust";
    if (ext == ".cmake" || p.filename() == "CMakeLists.txt") return "CMake";
    if (ext == ".json" || ext == ".toml" || ext == ".yml" || ext == ".yaml") return "Config/JSON";
    if (ext == ".md" || ext == ".txt") return "Docs/Text";
    if (ext == ".ps1" || ext == ".sh" || ext == ".py") return "Scripts";
    return "Other";
}

std::string WorkspaceHud::formatBytes(std::uint64_t bytes) {
    char buf[64]{};
    const double b = static_cast<double>(bytes);
    if (bytes >= 1024ULL * 1024ULL * 1024ULL) std::snprintf(buf, sizeof(buf), "%.2f GB", b / (1024.0 * 1024.0 * 1024.0));
    else if (bytes >= 1024ULL * 1024ULL) std::snprintf(buf, sizeof(buf), "%.2f MB", b / (1024.0 * 1024.0));
    else if (bytes >= 1024ULL) std::snprintf(buf, sizeof(buf), "%.1f KB", b / 1024.0);
    else std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
    return buf;
}

SystemMemStats WorkspaceHud::sampleSystemMemory() {
    SystemMemStats s;
#ifdef _WIN32
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        s.totalPhysBytes = ms.ullTotalPhys;
        s.availPhysBytes = ms.ullAvailPhys;
        s.memoryLoadPct = ms.dwMemoryLoad;
    }
    PROCESS_MEMORY_COUNTERS pmc{};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        s.processWorkingSetBytes = pmc.WorkingSetSize;
    }
#endif
    return s;
}

WorkspaceHudReport WorkspaceHud::scanWorkspace(const std::filesystem::path& workspaceRoot,
                                               zd::resolver::OperationCoordinator& coordinator,
                                               zd::events::EventHub* pulse) const {
    WorkspaceHudReport rep;
    rep.mem = sampleSystemMemory();
    if (workspaceRoot.empty()) return rep;
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return rep;

    std::map<std::string, LangLocStat> langs;
    std::map<std::string, std::uint64_t> dirs;
    std::error_code ec;
    auto it = std::filesystem::recursive_directory_iterator(
        workspaceRoot, std::filesystem::directory_options::skip_permission_denied, ec);
    const auto end = std::filesystem::recursive_directory_iterator();

    for (; it != end && !ec && rep.totalFiles < 6000; it.increment(ec)) {
        const auto name = it->path().filename().string();
        if (it->is_directory(ec)) {
            if (name == ".git" || name == ".jj" || name == "target" ||
                name == "node_modules" || name == "vcpkg_installed") {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (!it->is_regular_file(ec)) continue;
        const std::uint64_t sz = it->file_size(ec);
        if (ec) { ec.clear(); continue; }
        ++rep.totalFiles;
        rep.totalBytes += sz;

        const auto rel = std::filesystem::relative(it->path(), workspaceRoot, ec);
        const std::string relStr = ec ? name : rel.generic_string();
        const std::size_t slash = relStr.find('/');
        const std::string topDir = (slash == std::string::npos) ? "(root)" : relStr.substr(0, slash);
        dirs[topDir] += sz;

        const std::string lang = classifyLanguage(it->path());
        auto& ls = langs[lang];
        ls.language = lang;
        ++ls.files;
        ls.bytes += sz;
        if (lang != "Other") {
            const std::uint64_t lines = countLinesFast(it->path(), sz);
            ls.lines += lines;
            rep.totalLoc += lines;
        }
        rep.largestFiles.push_back({relStr, sz});
    }
    coordinator.release(lease);

    for (auto& [_, ls] : langs) rep.languages.push_back(std::move(ls));
    std::sort(rep.languages.begin(), rep.languages.end(),
              [](const LangLocStat& a, const LangLocStat& b) { return a.lines > b.lines; });

    for (auto& [d, bytes] : dirs) rep.topDirs.push_back({d, bytes});
    std::sort(rep.topDirs.begin(), rep.topDirs.end(),
              [](const DiskItemStat& a, const DiskItemStat& b) { return a.bytes > b.bytes; });
    if (rep.topDirs.size() > 12) rep.topDirs.resize(12);

    std::sort(rep.largestFiles.begin(), rep.largestFiles.end(),
              [](const DiskItemStat& a, const DiskItemStat& b) { return a.bytes > b.bytes; });
    if (rep.largestFiles.size() > 15) rep.largestFiles.resize(15);

    rep.ok = true;
    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.workspace_hud";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "WORKSPACE_HUD_SCANNED";
        ev.title = "HUD scanned " + std::to_string(rep.totalFiles) + " files (" + formatBytes(rep.totalBytes) + ")";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return rep;
}

} // namespace zd::extensions
