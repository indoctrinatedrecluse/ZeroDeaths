// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/build_optimizer.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>

namespace zd::extensions {

namespace {

void emitBuildOptEvent(zd::events::EventHub* pulse,
                       zd::events::EventSeverity sev,
                       const std::string& code,
                       const std::string& title,
                       const std::string& msg,
                       const std::string& dedupKey = {}) {
    if (!pulse) return;
    zd::events::PulseEvent ev;
    ev.source = "ext.build_opt";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = sev;
    ev.code = code;
    ev.title = title;
    ev.message = msg;
    ev.dedupKey = dedupKey;
    ev.actions = {"inspect_extensions"};
    pulse->publish(std::move(ev));
}

std::string toLowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool isCppSource(const std::filesystem::path& p) {
    const std::string ext = toLowerCopy(p.extension().string());
    return ext == ".cpp" || ext == ".cc" || ext == ".cxx";
}

bool isCppHeader(const std::filesystem::path& p) {
    const std::string ext = toLowerCopy(p.extension().string());
    return ext == ".hpp" || ext == ".hh" || ext == ".hxx" || ext == ".h";
}

const std::set<std::string>& heavyHeaders() {
    static const std::set<std::string> kHeavy = {
        "regex", "filesystem", "chrono", "iostream", "fstream", "sstream",
        "thread", "future", "mutex", "atomic", "algorithm", "unordered_map",
        "unordered_set", "map", "set", "windows.h", "imgui.h", "json.hpp",
    };
    return kHeavy;
}

bool looksStdHeader(const std::string& inc, bool angled) {
    if (!angled) return false;
    return inc.find('/') == std::string::npos && inc.find('\\') == std::string::npos &&
           inc.find('.') == std::string::npos;
}

} // namespace

void BuildOptimizer::registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "C++ Header Optimizer & PCH/Unity Studio";
    m.version = "1.0.0";
    m.kind = ExtensionKind::Analyzer;
    m.capabilities = {"workspace.read", "cpp.analyze", "workspace.write"};
    m.requiresExtensions = {
        {"zd.build.cmake", "", true, true},
        {"zd.cpp.includes", "", true, true},
    };
    m.provides = {"cpp.pch_optimizer", "cpp.unity_advisor"};
    m.ownsTargets = {"build_opt_panel"};
    m.priority = 57;
    m.state = LifecycleState::Enabled;
    extMgr.upsertManifest(std::move(m));

    emitBuildOptEvent(pulse,
                      zd::events::EventSeverity::Info,
                      "BUILD_OPT_READY",
                      "C++ Build Optimizer loaded",
                      "Analyzes header fan-in, heavy public includes, PCH candidates, and Unity groups.",
                      "ext.build_opt.ready");
}

BuildOptReport BuildOptimizer::analyzeWorkspace(const std::filesystem::path& workspaceRoot,
                                                const std::vector<std::filesystem::path>& files,
                                                zd::resolver::OperationCoordinator& coordinator,
                                                zd::events::EventHub* pulse,
                                                int pchThreshold) const {
    BuildOptReport report;
    const auto lease = coordinator.tryAcquire("ext:build_opt:scan", kExtensionId,
                                              zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) {
        emitBuildOptEvent(pulse, zd::events::EventSeverity::Warning, "BUILD_OPT_LEASE_BUSY",
                          "Build optimizer scan deferred", "Workspace read lease unavailable.");
        return report;
    }

    static const std::regex kIncRe(R"re(^\s*#\s*include\s*([<"])([^>"]+)[>"])re");
    std::map<std::string, int> counts;
    std::map<std::string, bool> isStdMap;
    std::map<std::string, std::vector<std::string>> dirSources;

    const auto& heavy = heavyHeaders();

    for (const auto& f : files) {
        const bool src = isCppSource(f);
        const bool hdr = isCppHeader(f);
        if (!src && !hdr) continue;

        std::ifstream in(f);
        if (!in) continue;
        ++report.filesScanned;

        std::error_code ec;
        std::filesystem::path rel = workspaceRoot.empty() ? f.filename() : std::filesystem::relative(f, workspaceRoot, ec);
        if (ec || rel.empty()) rel = f.filename();
        const std::string relStr = rel.generic_string();

        if (src) {
            const std::string dir = rel.parent_path().empty() ? "." : rel.parent_path().generic_string();
            dirSources[dir].push_back(relStr);
        }

        std::set<std::string> seenInFile;
        std::string line;
        int lineNo = 0;
        while (std::getline(in, line) && lineNo < 500) {
            ++lineNo;
            std::smatch m;
            if (!std::regex_search(line, m, kIncRe)) continue;
            const bool angled = (m[1].str() == "<");
            const std::string inc = m[2].str();
            const std::string lowInc = toLowerCopy(inc);
            const std::string baseLow = toLowerCopy(std::filesystem::path(inc).filename().string());

            if (seenInFile.insert(inc).second) {
                counts[inc]++;
                isStdMap[inc] = looksStdHeader(inc, angled);
            }
            if (hdr && (heavy.count(lowInc) > 0 || heavy.count(baseLow) > 0)) {
                report.publicWarnings.push_back({relStr, inc, lineNo});
            }
        }
    }

    coordinator.release(lease);

    for (const auto& [hdrName, cnt] : counts) {
        HeaderFanIn entry;
        entry.header = hdrName;
        entry.includeCount = cnt;
        entry.isStdHeader = isStdMap[hdrName];
        const std::string baseLow = toLowerCopy(std::filesystem::path(hdrName).filename().string());
        entry.isHeavyHeader = heavy.count(toLowerCopy(hdrName)) > 0 || heavy.count(baseLow) > 0;
        entry.recommendPch = (cnt >= std::max(1, pchThreshold)) && (entry.isStdHeader || entry.isHeavyHeader);
        report.topHeaders.push_back(std::move(entry));
    }

    std::sort(report.topHeaders.begin(), report.topHeaders.end(),
              [](const HeaderFanIn& a, const HeaderFanIn& b) {
                  if (a.recommendPch != b.recommendPch) return a.recommendPch > b.recommendPch;
                  if (a.includeCount != b.includeCount) return a.includeCount > b.includeCount;
                  return a.header < b.header;
              });
    if (report.topHeaders.size() > 40) {
        report.topHeaders.resize(40);
    }

    for (auto& [dir, srcs] : dirSources) {
        if (srcs.size() >= 3) {
            std::sort(srcs.begin(), srcs.end());
            report.unityGroups.push_back({dir, std::move(srcs)});
        }
    }
    std::sort(report.unityGroups.begin(), report.unityGroups.end(),
              [](const UnityGroupSuggestion& a, const UnityGroupSuggestion& b) {
                  return a.sourceFiles.size() > b.sourceFiles.size();
              });

    // Generate clean drop-in CMake PCH snippet
    std::ostringstream cmake;
    cmake << "# Generated by Zero Deaths — C++ Header Optimizer (zd.cpp.build_opt)\n";
    cmake << "# Include this file from CMakeLists.txt after defining your target.\n";
    cmake << "function(zd_apply_recommended_pch target_name)\n";
    cmake << "  target_precompile_headers(${target_name} PRIVATE\n";
    int pchCount = 0;
    for (const auto& h : report.topHeaders) {
        if (!h.recommendPch) continue;
        if (h.isStdHeader) cmake << "    <" << h.header << ">\n";
        else cmake << "    \"" << h.header << "\"\n";
        if (++pchCount >= 12) break;
    }
    if (pchCount == 0) {
        cmake << "    <string>\n    <vector>\n";
    }
    cmake << "  )\n";
    cmake << "endfunction()\n";
    if (!report.unityGroups.empty()) {
        cmake << "\n# Suggested Unity Build targets (>= 3 TUs per directory):\n";
        for (std::size_t i = 0; i < std::min<std::size_t>(report.unityGroups.size(), 6); ++i) {
            cmake << "# - " << report.unityGroups[i].directory << " ("
                  << report.unityGroups[i].sourceFiles.size() << " .cpp files)\n";
        }
    }
    report.generatedPchCmake = cmake.str();

    emitBuildOptEvent(pulse, zd::events::EventSeverity::Success, "BUILD_OPT_SCAN_DONE",
                      "Build optimizer analysis complete",
                      "Scanned " + std::to_string(report.filesScanned) + " file(s), " +
                          std::to_string(report.publicWarnings.size()) + " heavy public include warning(s), " +
                          std::to_string(report.unityGroups.size()) + " Unity group(s).");
    return report;
}

bool BuildOptimizer::writePchCmake(const std::filesystem::path& outPath,
                                   const std::string& cmakeContent,
                                   zd::preservation::PreservationService& preservation,
                                   zd::resolver::OperationCoordinator& coordinator,
                                   zd::events::EventHub* pulse,
                                   std::string* errorOut) const {
    const auto lease = coordinator.tryAcquire("ext:build_opt:cmake_write", kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        const std::string msg = "Could not acquire write lease for cmake/zd_pch.cmake.";
        if (errorOut) *errorOut = msg;
        emitBuildOptEvent(pulse, zd::events::EventSeverity::Warning, "BUILD_OPT_LEASE_BUSY",
                          "PCH CMake write deferred", msg);
        return false;
    }

    const auto res = preservation.atomicSave(outPath, cmakeContent, "build_opt_pch_cmake");
    coordinator.release(lease);

    if (!res.ok) {
        if (errorOut) *errorOut = res.error;
        emitBuildOptEvent(pulse, zd::events::EventSeverity::Error, "BUILD_OPT_WRITE_FAILED",
                          "Failed to write PCH CMake snippet", res.error);
        return false;
    }
    emitBuildOptEvent(pulse, zd::events::EventSeverity::Success, "BUILD_OPT_CMAKE_WRITTEN",
                      "Wrote PCH CMake snippet",
                      outPath.generic_string() + " saved atomically via WAL.");
    return true;
}

} // namespace zd::extensions
