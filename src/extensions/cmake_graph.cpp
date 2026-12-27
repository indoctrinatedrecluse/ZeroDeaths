// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/cmake_graph.hpp"

#include <fstream>
#include <regex>
#include <sstream>

namespace zd::extensions {

void CMakeGraphInspector::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "CMake Target & Link Inspector";
    m.version = "1.0.0";
    m.kind = ExtensionKind::Analyzer;
    m.capabilities = {"workspace.read", "diagnostics.publish"};
    m.requiresExtensions = {{"zd.build.cmake", "", true, true}};
    m.provides = {"build.target_graph"};
    m.ownsTargets = {"cmake_graph_inspector"};
    m.priority = 42;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.cmake_graph";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "CMAKE_GRAPH_READY";
        ev.title = "CMake Graph Inspector loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

CMakeGraphReport CMakeGraphInspector::parseCMakeLists(const std::string& text) {
    static const std::regex kExecRe(R"(\badd_executable\s*\(\s*([A-Za-z0-9_.\-]+))");
    static const std::regex kLibRe(R"(\badd_library\s*\(\s*([A-Za-z0-9_.\-]+))");
    static const std::regex kSubRe(R"(\badd_subdirectory\s*\(\s*\"?([A-Za-z0-9_./\-]+)\"?)");
    static const std::regex kLinkRe(R"(\btarget_link_libraries\s*\(\s*([A-Za-z0-9_.\-]+)\s+([^)]+)\))");

    CMakeGraphReport rep;
    auto ensureTarget = [&](const std::string& name, const std::string& kind) -> CMakeTargetNode& {
        for (auto& t : rep.targets) {
            if (t.name == name) return t;
        }
        rep.targets.push_back({name, kind, {}});
        return rep.targets.back();
    };

    for (std::sregex_iterator it(text.begin(), text.end(), kExecRe), end; it != end; ++it) {
        ensureTarget((*it)[1].str(), "executable");
    }
    for (std::sregex_iterator it(text.begin(), text.end(), kLibRe), end; it != end; ++it) {
        ensureTarget((*it)[1].str(), "library");
    }
    for (std::sregex_iterator it(text.begin(), text.end(), kSubRe), end; it != end; ++it) {
        rep.subdirectories.push_back((*it)[1].str());
    }
    for (std::sregex_iterator it(text.begin(), text.end(), kLinkRe), end; it != end; ++it) {
        auto& node = ensureTarget((*it)[1].str(), "library");
        std::istringstream iss((*it)[2].str());
        std::string tok;
        while (iss >> tok) {
            if (tok == "PRIVATE" || tok == "PUBLIC" || tok == "INTERFACE") continue;
            if (tok.rfind("$<", 0) == 0) continue;
            node.linkedLibs.push_back(tok);
        }
    }
    return rep;
}

CMakeGraphReport CMakeGraphInspector::inspectFile(const std::filesystem::path& cmakeListsPath,
                                                  zd::resolver::OperationCoordinator& coordinator,
                                                  zd::events::EventHub* pulse) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return {};
    std::ifstream in(cmakeListsPath, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    auto rep = parseCMakeLists(ss.str());
    coordinator.release(lease);

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.cmake_graph";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "CMAKE_GRAPH_PARSED";
        ev.title = "CMake graph: " + std::to_string(rep.targets.size()) + " target(s), " +
                   std::to_string(rep.subdirectories.size()) + " subdir(s)";
        ev.dedupKey = "ext.cmake_graph.parse";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return rep;
}

} // namespace zd::extensions
