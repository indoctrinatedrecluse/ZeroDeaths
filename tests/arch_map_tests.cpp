// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/architecture_map.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>

namespace {

int gPassed = 0;
int gFailed = 0;

void check(bool cond, const char* msg) {
    if (cond) ++gPassed;
    else {
        ++gFailed;
        std::cerr << "FAIL: " << msg << "\n";
    }
}

} // namespace

int main() {
    using namespace zd::extensions;
    zd::events::EventHub pulse;
    ExtensionManager extMgr;
    zd::resolver::OperationCoordinator coord;
    ArchitectureMap archMap;

    // 1. Foundry / Resolve / Pulse contract
    archMap.registerWithIde(extMgr, &pulse);
    const auto plan = extMgr.analyzeConflicts(zd::toolchains::ToolchainInventory{}, {});
    check(plan.valid, "Resolve plan stays valid with zd.ui.arch_map registered");
    check(pulse.sessionLogEntryCount() >= 1, "Pulse session log records arch_map registration event");

    // 2. Build Architecture graph with cyclic local #includes
    const auto tmpDir = std::filesystem::temp_directory_path() / "zd_arch_map_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir / "src", ec);
    {
        std::ofstream a(tmpDir / "src" / "a.hpp");
        a << "#pragma once\n#include \"b.hpp\"\n";
        std::ofstream b(tmpDir / "src" / "b.hpp");
        b << "#pragma once\n#include \"a.hpp\"\n";
    }
    MapBuildInput inp;
    inp.workspaceRoot = tmpDir;
    inp.sourceFiles = {"src/a.hpp", "src/b.hpp"};
    inp.targetLinks = {{"ZeroDeaths", {"zerodeaths_core"}}, {"zerodeaths_core", {}}};
    inp.fileChurn = {{"src/a.hpp", 12}, {"src/b.hpp", 3}};
    inp.fileDiags = {{"src/a.hpp", 2}};

    const auto g = archMap.buildGraph(MapLens::Architecture, inp, coord, &pulse);
    check(g.nodes.size() == 4, "Graph contains 2 targets + 2 files");
    check(g.cycleEdgeCount >= 1, "Detects cyclic #include between a.hpp and b.hpp");

    const auto nbrs = ArchitectureMap::neighborhoodOf(g, "file:src/a.hpp", 1);
    check(nbrs.count("file:src/a.hpp") && nbrs.count("file:src/b.hpp"), "BFS neighborhood finds linked neighbor");

    // 3. Live Debug lens
    inp.debugFrames = {
        {1, "main", "src/main.cpp", 42, 1},
        {2, "foo", "src/foo.cpp", 10, 1},
    };
    const auto dg = archMap.buildGraph(MapLens::LiveDebug, inp, coord, &pulse);
    check(dg.nodes.size() == 2 && dg.edges.size() == 1 && dg.edges[0].isDebugHot,
          "LiveDebug lens builds hot stack chain");

    // 4. SVG & Mermaid export + atomic WAL save
    const std::string svg = ArchitectureMap::exportSvg(g, "Test Map");
    const std::string mmd = ArchitectureMap::exportMermaid(g);
    check(svg.find("<svg") != std::string::npos && svg.find("a.hpp") != std::string::npos, "SVG export valid");
    check(mmd.find("flowchart LR") != std::string::npos && mmd.find("cycle") != std::string::npos,
          "Mermaid export marks cycle");

    zd::preservation::PreservationService pres(tmpDir / ".wal");
    std::string err;
    check(ArchitectureMap::saveExport(tmpDir / "map.svg", svg, pres, coord, &pulse, &err),
          "Atomic WAL SVG export succeeds");

    std::filesystem::remove_all(tmpDir, ec);
    std::cout << "arch_map_tests: " << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
