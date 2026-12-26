// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "debug/dap_client.hpp"
#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "intel/scip_index.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"

#include <filesystem>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace zd::extensions {

enum class MapLens {
    Architecture,  // CMake targets, files, #include edges & cycles
    CallAndSymbol, // SCIP symbols & caller/callee links
    ChurnAndRisk,  // Git churn, warnings/errors & TODO density
    LiveDebug      // Active lldb-dap paused stack illuminated
};

enum class MapNodeKind {
    Target,
    Module,
    File,
    Symbol,
    DebugFrame
};

struct MapNode {
    std::string id;
    std::string label;
    std::string group; // directory or target module
    std::string filePath;
    int line = 1;
    MapNodeKind kind = MapNodeKind::File;
    int churnScore = 0;
    int diagCount = 0;
    int todoCount = 0;
    int debugFrameIndex = -1; // >= 0 when active on paused DAP call stack
    bool collapsed = false;
    float x = 0.0f;
    float y = 0.0f;
    bool pinned = false;
};

struct MapEdge {
    std::string fromId;
    std::string toId;
    std::string kind; // "link", "include", "call", "ref", "stack"
    bool isCycle = false;
    bool isDebugHot = false;
};

struct MapGraph {
    MapLens lens = MapLens::Architecture;
    std::vector<MapNode> nodes;
    std::vector<MapEdge> edges;
    int cycleEdgeCount = 0;
    std::string summary;
};

struct MapBuildInput {
    std::filesystem::path workspaceRoot;
    std::vector<std::pair<std::string, std::vector<std::string>>> targetLinks; // target -> linked deps
    std::vector<std::string> sourceFiles; // workspace-relative paths
    std::unordered_map<std::string, int> fileChurn; // relPath -> commit/churn count
    std::unordered_map<std::string, int> fileDiags; // relPath -> warning+error count
    std::unordered_map<std::string, int> fileTodos; // relPath -> todo count
    const zd::intel::ScipIndex* scip = nullptr;
    std::vector<zd::debug::StackFrameInfo> debugFrames;
    std::size_t maxNodes = 80;
};

/// Interactive Architecture & Runtime Map engine (`zd.ui.arch_map`).
/// Builds unified multi-lens spatial graphs from live CMake targets, #include dependencies,
/// SCIP symbols, Git churn, diagnostics, TODOs, and paused lldb-dap stack frames.
class ArchitectureMap {
  public:
    static constexpr const char* kExtensionId = "zd.ui.arch_map";

    static const char* lensLabel(MapLens lens);

    void registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse = nullptr);

    /// Builds a graph for the requested lens using real live IDE data (under SharedRead lease).
    MapGraph buildGraph(MapLens lens,
                        const MapBuildInput& input,
                        zd::resolver::OperationCoordinator& coordinator,
                        zd::events::EventHub* pulse = nullptr) const;

    /// Computes a deterministic layered + force-relaxed layout for `graph.nodes`.
    static void computeLayout(MapGraph& graph);

    /// Marks cyclic edges (DFS back-edges / SCC members) and returns total cyclic edge count.
    static int markCycles(MapGraph& graph);

    /// Returns node IDs within `maxHops` (incoming + outgoing) of `seedNodeId`.
    static std::unordered_set<std::string> neighborhoodOf(const MapGraph& graph,
                                                          const std::string& seedNodeId,
                                                          int maxHops = 2);

    /// Exports graph to standalone SVG markup (vector diagram with glow styling).
    static std::string exportSvg(const MapGraph& graph, const std::string& title = "Zero Deaths Architecture Map");

    /// Exports graph to GitHub/Mermaid flowchart syntax.
    static std::string exportMermaid(const MapGraph& graph);

    /// Atomically saves SVG or Mermaid export to disk under ExclusiveWrite lease with WAL backup.
    static bool saveExport(const std::filesystem::path& outPath,
                           const std::string& content,
                           zd::preservation::PreservationService& preservation,
                           zd::resolver::OperationCoordinator& coordinator,
                           zd::events::EventHub* pulse = nullptr,
                           std::string* errorOut = nullptr);
};

} // namespace zd::extensions
