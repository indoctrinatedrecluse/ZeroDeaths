// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/include_manager.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>

namespace zd::extensions {

namespace {

bool isHeaderExt(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return ext == ".h" || ext == ".hpp" || ext == ".hh" || ext == ".hxx";
}

std::string readText(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

} // namespace

void IncludeManager::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Header / Include Guard Manager";
    m.version = "1.0.0";
    m.kind = ExtensionKind::Analyzer;
    m.capabilities = {"workspace.read", "file.write", "diagnostics.publish"};
    m.requiresExtensions = {{"zd.lsp.clangd", "", true, false}};
    m.provides = {"cpp.includes"};
    m.ownsTargets = {"include_analyzer"};
    m.priority = 59;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.includes";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "INCLUDES_READY";
        ev.title = "Include Guard Manager loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

bool IncludeManager::hasIncludeGuard(const std::string& headerText) {
    if (headerText.find("#pragma once") != std::string::npos) return true;
    const auto ifndefPos = headerText.find("#ifndef ");
    if (ifndefPos != std::string::npos) {
        const auto defPos = headerText.find("#define ", ifndefPos);
        if (defPos != std::string::npos) return true;
    }
    return false;
}

std::vector<std::string> IncludeManager::extractLocalIncludes(const std::string& sourceText) {
    std::vector<std::string> out;
    std::istringstream iss(sourceText);
    std::string line;
    while (std::getline(iss, line)) {
        const auto incPos = line.find("#include");
        if (incPos == std::string::npos) continue;
        const auto q1 = line.find('"', incPos);
        if (q1 == std::string::npos) continue;
        const auto q2 = line.find('"', q1 + 1);
        if (q2 == std::string::npos || q2 <= q1 + 1) continue;
        out.push_back(line.substr(q1 + 1, q2 - q1 - 1));
    }
    return out;
}

IncludeReport IncludeManager::analyzeHeaders(const std::filesystem::path& workspaceRoot,
                                             const std::vector<std::filesystem::path>& files,
                                             zd::resolver::OperationCoordinator& coordinator,
                                             zd::events::EventHub* pulse) const {
    IncludeReport report;
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return report;

    std::error_code ec;
    std::map<std::string, std::string> byRel;
    std::map<std::string, std::string> byName;
    std::map<std::string, std::vector<std::string>> adj;

    for (const auto& fp : files) {
        if (!isHeaderExt(fp)) continue;
        const std::string g = fp.generic_string();
        if (g.find("/third_party/") != std::string::npos) continue;

        const std::string rel = workspaceRoot.empty()
                                    ? fp.filename().string()
                                    : std::filesystem::relative(fp, workspaceRoot, ec).generic_string();
        const std::string text = readText(fp);
        ++report.headersScanned;
        byRel[rel] = fp.string();
        byName[fp.filename().string()] = rel;

        if (!hasIncludeGuard(text)) {
            ++report.missingGuards;
            report.findings.push_back({fp.string(), rel, "missing_guard", "Missing #pragma once or #ifndef guard"});
        }
        adj[rel] = extractLocalIncludes(text);
    }

    // Detect 2-node / DFS circular #include cycles among local workspace headers
    std::set<std::string> visited;
    std::set<std::string> inStack;
    std::set<std::string> reportedCycles;
    std::function<void(const std::string&)> dfs = [&](const std::string& u) {
        visited.insert(u);
        inStack.insert(u);
        auto it = adj.find(u);
        if (it != adj.end()) {
            for (const auto& rawInc : it->second) {
                std::string target;
                if (byRel.count(rawInc)) target = rawInc;
                else {
                    const std::string fname = std::filesystem::path(rawInc).filename().string();
                    if (byName.count(fname)) target = byName[fname];
                }
                if (target.empty()) continue;
                if (inStack.count(target)) {
                    const std::string key = (u < target) ? (u + "<->" + target) : (target + "<->" + u);
                    if (reportedCycles.insert(key).second) {
                        ++report.cyclesFound;
                        report.findings.push_back({byRel[u], u, "cycle", "Circular include involving " + target});
                    }
                } else if (!visited.count(target)) {
                    dfs(target);
                }
            }
        }
        inStack.erase(u);
    };
    for (const auto& [rel, _] : byRel) {
        if (!visited.count(rel)) dfs(rel);
    }

    coordinator.release(lease);

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.includes";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = (report.cyclesFound > 0 || report.missingGuards > 0)
                          ? zd::events::EventSeverity::Warning
                          : zd::events::EventSeverity::Success;
        ev.code = "INCLUDES_ANALYZED";
        ev.title = "Headers scanned: " + std::to_string(report.headersScanned) +
                   " (" + std::to_string(report.missingGuards) + " missing guard, " +
                   std::to_string(report.cyclesFound) + " cycle)";
        ev.dedupKey = "ext.includes.scan";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return report;
}

bool IncludeManager::insertPragmaOnceAtomic(const std::filesystem::path& headerPath,
                                            zd::preservation::PreservationService& preservation,
                                            zd::resolver::OperationCoordinator& coordinator,
                                            zd::events::EventHub& pulse,
                                            std::string* errorOut) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Headers resource currently leased";
        return false;
    }
    const std::string current = readText(headerPath);
    if (current.find("#pragma once") != std::string::npos) {
        coordinator.release(lease);
        return true;
    }
    const std::string updated = "#pragma once\n\n" + current;
    auto sr = preservation.atomicSave(headerPath, updated, "pragma-once-fix");
    coordinator.release(lease);
    if (!sr.ok) {
        if (errorOut) *errorOut = sr.error;
        return false;
    }
    zd::events::PulseEvent ev;
    ev.source = "ext.includes";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = zd::events::EventSeverity::Success;
    ev.code = "PRAGMA_ONCE_ADDED";
    ev.title = "Added #pragma once to " + headerPath.filename().string();
    ev.resourceFile = headerPath.string();
    ev.resourceLine = 1;
    ev.actions = {"open_source"};
    pulse.publish(std::move(ev));
    return true;
}

} // namespace zd::extensions
