// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/architecture_map.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <queue>
#include <regex>
#include <set>
#include <sstream>

namespace zd::extensions {

namespace {

void emitMapEvent(zd::events::EventHub* pulse,
                  zd::events::EventSeverity sev,
                  const std::string& code,
                  const std::string& title,
                  const std::string& msg) {
    if (!pulse) return;
    zd::events::PulseEvent ev;
    ev.source = "ext.arch_map";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = sev;
    ev.code = code;
    ev.title = title;
    ev.message = msg;
    ev.actions = {"inspect_extensions"};
    pulse->publish(std::move(ev));
}

std::string xmlEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out.push_back(c); break;
        }
    }
    return out;
}

std::string mermaidId(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') out.push_back(c);
        else out.push_back('_');
    }
    return out.empty() ? "node" : out;
}

std::vector<std::string> scanLocalIncludes(const std::filesystem::path& filePath) {
    std::vector<std::string> out;
    std::ifstream in(filePath);
    if (!in) return out;
    static const std::regex kIncRe(R"re(^\s*#\s*include\s*"([^"]+)")re");
    std::string line;
    int lineCount = 0;
    while (std::getline(in, line) && lineCount++ < 350) {
        std::smatch m;
        if (std::regex_search(line, m, kIncRe)) {
            out.push_back(m[1].str());
        }
    }
    return out;
}

std::string moduleGroupOf(const std::string& rel) {
    std::string norm = rel;
    std::replace(norm.begin(), norm.end(), '\\', '/');
    const auto slash = norm.find('/');
    if (slash == std::string::npos) return "root";
    const auto second = norm.find('/', slash + 1);
    return second == std::string::npos ? norm.substr(0, slash) : norm.substr(0, second);
}

std::string fileNameOf(const std::string& rel) {
    return std::filesystem::path(rel).filename().string();
}

} // namespace

const char* ArchitectureMap::lensLabel(MapLens lens) {
    switch (lens) {
    case MapLens::Architecture: return "Architecture";
    case MapLens::CallAndSymbol: return "Call & Symbol";
    case MapLens::ChurnAndRisk: return "Blast-Radius / Churn";
    case MapLens::LiveDebug: return "Live Debug / Trace";
    }
    return "Architecture";
}

void ArchitectureMap::registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Interactive Architecture & Runtime Map";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"ui.canvas", "workspace.read", "scip.read", "debug.read", "workspace.write"};
    m.requiresExtensions = {
        {"zd.build.graph", "", true, true},
        {"zd.ui.dep_matrix", "", true, true},
        {"zd.ui.git_heatmap", "", true, true},
    };
    m.provides = {"ui.arch_map", "intel.spatial_graph"};
    m.ownsTargets = {"arch_map_canvas"};
    m.priority = 62;
    m.state = LifecycleState::Enabled;
    extMgr.upsertManifest(std::move(m));
    emitMapEvent(pulse, zd::events::EventSeverity::Info, "EXT_LOADED",
                 "Architecture & Runtime Map ready",
                 "Spatial multi-lens graph canvas registered.");
}

MapGraph ArchitectureMap::buildGraph(MapLens lens,
                                     const MapBuildInput& input,
                                     zd::resolver::OperationCoordinator& coordinator,
                                     zd::events::EventHub* pulse) const {
    auto lease = coordinator.tryAcquire("arch_map.build", kExtensionId,
                                        zd::resolver::LeaseMode::SharedRead);
    MapGraph g;
    g.lens = lens;
    if (!lease.valid()) {
        g.summary = "Architecture map is busy (another build/export is in progress).";
        emitMapEvent(pulse, zd::events::EventSeverity::Warning, "MAP_BUSY",
                     "Architecture Map busy", g.summary);
        return g;
    }
    std::unordered_map<std::string, std::size_t> nodeIndex;
    auto addNode = [&](MapNode n) -> bool {
        if (nodeIndex.count(n.id)) return true;
        if (g.nodes.size() >= input.maxNodes) return false;
        nodeIndex[n.id] = g.nodes.size();
        g.nodes.push_back(std::move(n));
        return true;
    };
    std::set<std::pair<std::string, std::string>> edgeDedup;
    auto addEdge = [&](const std::string& from, const std::string& to, const std::string& kind, bool hot = false) {
        if (from == to || !nodeIndex.count(from) || !nodeIndex.count(to)) return;
        if (!edgeDedup.insert({from, to}).second) return;
        g.edges.push_back({from, to, kind, false, hot});
    };

    if (lens == MapLens::Architecture || lens == MapLens::ChurnAndRisk) {
        // 1. Add CMake targets in Architecture lens
        if (lens == MapLens::Architecture) {
            for (const auto& [tgt, deps] : input.targetLinks) {
                MapNode n;
                n.id = "tgt:" + tgt;
                n.label = tgt;
                n.group = "targets";
                n.kind = MapNodeKind::Target;
                addNode(std::move(n));
            }
            for (const auto& [tgt, deps] : input.targetLinks) {
                for (const auto& d : deps) {
                    if (nodeIndex.count("tgt:" + d)) addEdge("tgt:" + tgt, "tgt:" + d, "link");
                }
            }
        }

        // 2. Add source files (sorted by risk score for Churn lens so hotspots appear first)
        std::vector<std::string> files = input.sourceFiles;
        if (lens == MapLens::ChurnAndRisk) {
            std::sort(files.begin(), files.end(), [&](const std::string& a, const std::string& b) {
                const int sa = (input.fileChurn.count(a) ? input.fileChurn.at(a) : 0) +
                               (input.fileDiags.count(a) ? input.fileDiags.at(a) * 5 : 0) +
                               (input.fileTodos.count(a) ? input.fileTodos.at(a) * 2 : 0);
                const int sb = (input.fileChurn.count(b) ? input.fileChurn.at(b) : 0) +
                               (input.fileDiags.count(b) ? input.fileDiags.at(b) * 5 : 0) +
                               (input.fileTodos.count(b) ? input.fileTodos.at(b) * 2 : 0);
                return sa > sb;
            });
        }
        std::unordered_map<std::string, std::string> bySuffix;
        for (const auto& rel : files) {
            std::string norm = rel;
            std::replace(norm.begin(), norm.end(), '\\', '/');
            MapNode n;
            n.id = "file:" + norm;
            n.label = fileNameOf(norm);
            n.group = moduleGroupOf(norm);
            n.filePath = (input.workspaceRoot.empty() ? std::filesystem::path(norm)
                                                      : (input.workspaceRoot / norm)).generic_string();
            n.kind = MapNodeKind::File;
            if (auto it = input.fileChurn.find(norm); it != input.fileChurn.end()) n.churnScore = it->second;
            if (auto it = input.fileDiags.find(norm); it != input.fileDiags.end()) n.diagCount = it->second;
            if (auto it = input.fileTodos.find(norm); it != input.fileTodos.end()) n.todoCount = it->second;
            if (!addNode(std::move(n))) break;
            bySuffix[norm] = "file:" + norm;
            bySuffix[fileNameOf(norm)] = "file:" + norm;
        }

        // 3. Scan #include "..." edges between included files
        for (const auto& node : g.nodes) {
            if (node.kind != MapNodeKind::File || input.workspaceRoot.empty()) continue;
            const auto incs = scanLocalIncludes(node.filePath);
            for (const auto& inc : incs) {
                std::string normInc = inc;
                std::replace(normInc.begin(), normInc.end(), '\\', '/');
                auto it = bySuffix.find(normInc);
                if (it == bySuffix.end()) it = bySuffix.find(fileNameOf(normInc));
                if (it != bySuffix.end()) {
                    addEdge(node.id, it->second, "include");
                }
            }
        }
    } else if (lens == MapLens::CallAndSymbol) {
        if (input.scip) {
            const auto syms = input.scip->findSymbols("");
            for (const auto& s : syms) {
                MapNode n;
                n.id = "sym:" + s.symbol;
                n.label = s.displayName.empty() ? s.symbol : s.displayName;
                n.group = moduleGroupOf(s.file);
                n.filePath = s.file;
                n.line = std::max(1, s.line);
                n.kind = MapNodeKind::Symbol;
                if (!addNode(std::move(n))) break;
            }
            for (const auto& s : syms) {
                const auto sum = input.scip->toSummaryJson(s.symbol);
                if (sum.contains("dependencies") && sum["dependencies"].is_array()) {
                    for (const auto& dep : sum["dependencies"]) {
                        if (dep.is_string()) addEdge("sym:" + s.symbol, "sym:" + dep.get<std::string>(), "call");
                    }
                }
                if (sum.contains("callers") && sum["callers"].is_array()) {
                    for (const auto& c : sum["callers"]) {
                        if (c.is_string()) addEdge("sym:" + c.get<std::string>(), "sym:" + s.symbol, "call");
                    }
                }
            }
        }
    } else if (lens == MapLens::LiveDebug) {
        std::string prevId;
        for (std::size_t i = 0; i < input.debugFrames.size(); ++i) {
            const auto& f = input.debugFrames[i];
            MapNode n;
            n.id = "dbg:" + std::to_string(i) + ":" + f.name;
            n.label = "#" + std::to_string(i) + " " + f.name;
            n.group = f.sourcePath.empty() ? "frame" : fileNameOf(f.sourcePath);
            n.filePath = f.sourcePath;
            n.line = std::max(1, f.line);
            n.kind = MapNodeKind::DebugFrame;
            n.debugFrameIndex = static_cast<int>(i);
            addNode(std::move(n));
            if (!prevId.empty()) addEdge(prevId, "dbg:" + std::to_string(i) + ":" + f.name, "stack", true);
            prevId = "dbg:" + std::to_string(i) + ":" + f.name;
        }
    }

    g.cycleEdgeCount = markCycles(g);
    computeLayout(g);
    g.summary = std::string(lensLabel(lens)) + ": " + std::to_string(g.nodes.size()) + " nodes, " +
                std::to_string(g.edges.size()) + " edges" +
                (g.cycleEdgeCount > 0 ? (", " + std::to_string(g.cycleEdgeCount) + " cyclic") : "");

    if (lease.valid()) coordinator.release(lease);
    emitMapEvent(pulse, zd::events::EventSeverity::Info, "MAP_REBUILT",
                 "Architecture Map updated", g.summary);
    return g;
}

int ArchitectureMap::markCycles(MapGraph& graph) {
    std::unordered_map<std::string, std::vector<std::size_t>> adj;
    for (std::size_t i = 0; i < graph.edges.size(); ++i) {
        graph.edges[i].isCycle = false;
        adj[graph.edges[i].fromId].push_back(i);
    }
    std::unordered_map<std::string, int> state; // 0=unvisited, 1=visiting, 2=done
    int cyc = 0;
    std::function<void(const std::string&)> dfs = [&](const std::string& u) {
        state[u] = 1;
        auto it = adj.find(u);
        if (it != adj.end()) {
            for (std::size_t ei : it->second) {
                const std::string& v = graph.edges[ei].toId;
                const int st = state[v];
                if (st == 1) {
                    graph.edges[ei].isCycle = true;
                    ++cyc;
                } else if (st == 0) {
                    dfs(v);
                }
            }
        }
        state[u] = 2;
    };
    for (const auto& n : graph.nodes) {
        if (state[n.id] == 0) dfs(n.id);
    }
    return cyc;
}

void ArchitectureMap::computeLayout(MapGraph& graph) {
    if (graph.nodes.empty()) return;
    if (graph.lens == MapLens::LiveDebug) {
        for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
            if (!graph.nodes[i].pinned) {
                graph.nodes[i].x = 120.0f;
                graph.nodes[i].y = 80.0f + static_cast<float>(i) * 92.0f;
            }
        }
        return;
    }

    // Group nodes into vertical module columns for immediate architectural readability
    std::map<std::string, std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
        groups[graph.nodes[i].group.empty() ? "default" : graph.nodes[i].group].push_back(i);
    }
    float colX = 110.0f;
    for (const auto& [grp, idxs] : groups) {
        (void)grp;
        int row = 0;
        for (std::size_t ni : idxs) {
            if (!graph.nodes[ni].pinned) {
                const int subCol = row / 10;
                const int subRow = row % 10;
                graph.nodes[ni].x = colX + static_cast<float>(subCol) * 210.0f;
                graph.nodes[ni].y = 80.0f + static_cast<float>(subRow) * 76.0f;
            }
            ++row;
        }
        const int extraCols = std::max(0, (static_cast<int>(idxs.size()) - 1) / 10);
        colX += 245.0f + static_cast<float>(extraCols) * 210.0f;
    }
}

std::unordered_set<std::string> ArchitectureMap::neighborhoodOf(const MapGraph& graph,
                                                                const std::string& seedNodeId,
                                                                int maxHops) {
    std::unordered_set<std::string> visited;
    if (seedNodeId.empty()) return visited;
    std::unordered_map<std::string, std::vector<std::string>> undir;
    for (const auto& e : graph.edges) {
        undir[e.fromId].push_back(e.toId);
        undir[e.toId].push_back(e.fromId);
    }
    std::queue<std::pair<std::string, int>> q;
    q.push({seedNodeId, 0});
    visited.insert(seedNodeId);
    while (!q.empty()) {
        auto [u, d] = q.front();
        q.pop();
        if (d >= maxHops) continue;
        auto it = undir.find(u);
        if (it == undir.end()) continue;
        for (const auto& v : it->second) {
            if (visited.insert(v).second) q.push({v, d + 1});
        }
    }
    return visited;
}

std::string ArchitectureMap::exportSvg(const MapGraph& graph, const std::string& title) {
    float maxX = 800.0f, maxY = 500.0f;
    std::unordered_map<std::string, const MapNode*> byId;
    for (const auto& n : graph.nodes) {
        byId[n.id] = &n;
        maxX = std::max(maxX, n.x + 220.0f);
        maxY = std::max(maxY, n.y + 100.0f);
    }
    std::ostringstream oss;
    oss << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << static_cast<int>(maxX)
        << "\" height=\"" << static_cast<int>(maxY) << "\" style=\"background:#0a0d12\">\n"
        << "<text x=\"24\" y=\"34\" fill=\"#eae4d7\" font-family=\"monospace\" font-size=\"18\">"
        << xmlEscape(title) << " (" << xmlEscape(graph.summary) << ")</text>\n";
    for (const auto& e : graph.edges) {
        if (!byId.count(e.fromId) || !byId.count(e.toId)) continue;
        const auto* a = byId[e.fromId];
        const auto* b = byId[e.toId];
        const char* stroke = e.isCycle ? "#ff3b52" : (e.isDebugHot ? "#f4c44e" : "#4f627a");
        oss << "<line x1=\"" << (a->x + 75) << "\" y1=\"" << (a->y + 18)
            << "\" x2=\"" << (b->x + 75) << "\" y2=\"" << (b->y + 18)
            << "\" stroke=\"" << stroke << "\" stroke-width=\"" << (e.isCycle || e.isDebugHot ? 2.2 : 1.3)
            << "\" stroke-opacity=\"0.8\"/>\n";
    }
    for (const auto& n : graph.nodes) {
        const char* border = (n.diagCount > 0) ? "#ff3b52"
                           : (n.debugFrameIndex >= 0) ? "#f4c44e"
                           : (n.kind == MapNodeKind::Target) ? "#59b5ff" : "#5a687c";
        oss << "<rect x=\"" << n.x << "\" y=\"" << n.y
            << "\" width=\"164\" height=\"36\" rx=\"6\" fill=\"#151a24\" stroke=\"" << border
            << "\" stroke-width=\"1.4\"/>\n"
            << "<text x=\"" << (n.x + 10) << "\" y=\"" << (n.y + 22)
            << "\" fill=\"#eae4d7\" font-family=\"monospace\" font-size=\"12\">"
            << xmlEscape(n.label) << "</text>\n";
    }
    oss << "</svg>\n";
    return oss.str();
}

std::string ArchitectureMap::exportMermaid(const MapGraph& graph) {
    auto esc = [](std::string s) {
        std::string out;
        out.reserve(s.size());
        for (char c : s) {
            if (c == '"') out += "&quot;";
            else if (c == '\n' || c == '\r') out.push_back(' ');
            else out.push_back(c);
        }
        return out;
    };
    std::ostringstream oss;
    oss << "flowchart LR\n";
    for (const auto& n : graph.nodes) {
        oss << "  " << mermaidId(n.id) << "[\"" << esc(n.label) << "\"]\n";
    }
    for (const auto& e : graph.edges) {
        oss << "  " << mermaidId(e.fromId)
            << (e.isCycle ? " -. cycle .-> " : " --> ")
            << mermaidId(e.toId) << "\n";
    }
    return oss.str();
}

bool ArchitectureMap::saveExport(const std::filesystem::path& outPath,
                                 const std::string& content,
                                 zd::preservation::PreservationService& preservation,
                                 zd::resolver::OperationCoordinator& coordinator,
                                 zd::events::EventHub* pulse,
                                 std::string* errorOut) {
    auto lease = coordinator.tryAcquire("arch_map.export", kExtensionId,
                                        zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Architecture Map export already in progress.";
        emitMapEvent(pulse, zd::events::EventSeverity::Warning, "EXPORT_BUSY",
                     "Architecture Map export deferred", "Another export holds the lease.");
        return false;
    }
    const auto sr = preservation.atomicSave(outPath, content, "arch-map-export");
    coordinator.release(lease);
    if (!sr.ok) {
        if (errorOut) *errorOut = sr.error;
        emitMapEvent(pulse, zd::events::EventSeverity::Error, "EXPORT_FAILED",
                     "Architecture Map export failed", sr.error);
        return false;
    }
    emitMapEvent(pulse, zd::events::EventSeverity::Info, "EXPORT_OK",
                 "Exported Architecture Map", outPath.string());
    return true;
}

} // namespace zd::extensions
