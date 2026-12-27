// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/dep_matrix.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace zd::extensions {

namespace {

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string extractQuotedInclude(const std::string& line) {
    std::size_t i = 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
    if (i >= line.size() || line[i] != '#') return {};
    const std::size_t inc = line.find("include", i + 1);
    if (inc == std::string::npos) return {};
    const std::size_t q1 = line.find('"', inc + 7);
    if (q1 == std::string::npos) return {};
    const std::size_t q2 = line.find('"', q1 + 1);
    if (q2 == std::string::npos || q2 <= q1 + 1) return {};
    return line.substr(q1 + 1, q2 - q1 - 1);
}

bool isCppFile(const std::filesystem::path& p) {
    const std::string ext = toLower(p.extension().string());
    return ext == ".cpp" || ext == ".cc" || ext == ".cxx" || ext == ".c" ||
           ext == ".hpp" || ext == ".hh" || ext == ".hxx" || ext == ".h";
}

} // namespace

void DepMatrixAnalyzer::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Header / Module Dependency Matrix";
    m.version = "1.0.0";
    m.kind = ExtensionKind::Analyzer;
    m.capabilities = {"workspace.read"};
    m.provides = {"ui.dep_matrix"};
    m.ownsTargets = {"dep_matrix_panel"};
    m.priority = 54;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.dep_matrix";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "DEP_MATRIX_READY";
        ev.title = "Dependency Matrix loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

DepMatrixReport DepMatrixAnalyzer::buildFromSources(
    const std::vector<std::pair<std::string, std::string>>& filesAndContents,
    std::size_t maxModules) {
    DepMatrixReport rep;
    const std::size_t n = std::min(filesAndContents.size(), maxModules);
    if (n == 0) return rep;

    rep.modules.reserve(n);
    rep.modulePaths.reserve(n);
    std::unordered_map<std::string, std::size_t> byBase;
    std::unordered_map<std::string, std::size_t> byRel;

    for (std::size_t i = 0; i < n; ++i) {
        std::string norm = filesAndContents[i].first;
        std::replace(norm.begin(), norm.end(), '\\', '/');
        const std::filesystem::path fp(norm);
        rep.modules.push_back(fp.filename().string());
        rep.modulePaths.push_back(norm);
        byBase[toLower(fp.filename().string())] = i;
        byRel[toLower(norm)] = i;
    }

    rep.adjacency.assign(n, std::vector<int>(n, 0));
    rep.fanOut.assign(n, 0);
    rep.fanIn.assign(n, 0);

    for (std::size_t i = 0; i < n; ++i) {
        std::istringstream iss(filesAndContents[i].second);
        std::string line;
        while (std::getline(iss, line)) {
            const std::string inc = extractQuotedInclude(line);
            if (inc.empty()) continue;
            std::string incNorm = inc;
            std::replace(incNorm.begin(), incNorm.end(), '\\', '/');
            const std::string incLow = toLower(incNorm);
            const std::string baseLow = toLower(std::filesystem::path(incNorm).filename().string());

            std::size_t target = n;
            if (auto it = byRel.find(incLow); it != byRel.end()) target = it->second;
            else if (auto it2 = byBase.find(baseLow); it2 != byBase.end()) target = it2->second;
            else {
                for (const auto& [rel, idx] : byRel) {
                    if (rel.size() > incLow.size() &&
                        rel.compare(rel.size() - incLow.size(), incLow.size(), incLow) == 0) {
                        target = idx;
                        break;
                    }
                }
            }
            if (target < n && target != i && rep.adjacency[i][target] == 0) {
                rep.adjacency[i][target] = 1;
                ++rep.fanOut[i];
                ++rep.fanIn[target];
                ++rep.totalEdges;
            }
        }
    }

    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = i + 1; j < n; ++j) {
            if (rep.adjacency[i][j] > 0 && rep.adjacency[j][i] > 0) {
                rep.cyclicPairs.push_back({static_cast<int>(i), static_cast<int>(j)});
            }
        }
    }
    return rep;
}

DepMatrixReport DepMatrixAnalyzer::scanWorkspace(const std::filesystem::path& workspaceRoot,
                                                 const std::vector<std::filesystem::path>& files,
                                                 zd::resolver::OperationCoordinator& coordinator,
                                                 zd::events::EventHub* pulse,
                                                 std::size_t maxModules) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return {};

    std::vector<std::pair<std::string, std::string>> sources;
    for (const auto& f : files) {
        if (sources.size() >= maxModules) break;
        if (!isCppFile(f)) continue;
        std::ifstream in(f, std::ios::binary);
        if (!in) continue;
        std::ostringstream ss;
        ss << in.rdbuf();
        std::error_code ec;
        const auto rel = std::filesystem::relative(f, workspaceRoot, ec);
        sources.push_back({ec ? f.filename().string() : rel.generic_string(), ss.str()});
    }
    coordinator.release(lease);

    auto rep = buildFromSources(sources, maxModules);
    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.dep_matrix";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = rep.cyclicPairs.empty() ? zd::events::EventSeverity::Info : zd::events::EventSeverity::Warning;
        ev.code = "DEP_MATRIX_SCANNED";
        ev.title = "Dependency Matrix: " + std::to_string(rep.modules.size()) + " modules, " +
                   std::to_string(rep.totalEdges) + " edges";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return rep;
}

} // namespace zd::extensions
