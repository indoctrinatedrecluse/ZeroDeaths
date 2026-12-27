// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/test_adapters.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <regex>
#include <sstream>

namespace zd::extensions {

namespace {

bool isTestSource(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return ext == ".cpp" || ext == ".cc" || ext == ".cxx";
}

} // namespace

void TestFrameworkAdapter::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Test Framework Adapter (GTest/Catch2/doctest)";
    m.version = "1.0.0";
    m.kind = ExtensionKind::ToolIntegration;
    m.capabilities = {"workspace.read", "test.discover"};
    m.requiresExtensions = {{"zd.build.cmake", "", true, false}};
    m.provides = {"test.discovery"};
    m.ownsTargets = {"test_adapter"};
    m.priority = 60;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.test_adapters";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "TEST_ADAPTERS_READY";
        ev.title = "Test Framework Adapter loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

std::vector<DiscoveredTestCase> TestFrameworkAdapter::scanText(const std::string& text,
                                                               const std::string& file,
                                                               const std::string& relPath) {
    static const std::regex kGtestRe(R"(\bTEST(?:_F|_P)?\s*\(\s*([A-Za-z0-9_]+)\s*,\s*([A-Za-z0-9_]+)\s*\))");
    static const std::regex kCatchRe(R"(\b(?:TEST_CASE|SCENARIO)\s*\(\s*\"([^\"]+)\")");

    std::vector<DiscoveredTestCase> out;
    std::istringstream iss(text);
    std::string line;
    int lineNo = 0;
    while (std::getline(iss, line)) {
        ++lineNo;
        std::smatch m;
        if (std::regex_search(line, m, kGtestRe)) {
            out.push_back({"gtest", m[1].str(), m[2].str(), file, relPath, lineNo});
        } else if (std::regex_search(line, m, kCatchRe)) {
            const bool isDoctest = (text.find("doctest") != std::string::npos);
            out.push_back({isDoctest ? "doctest" : "catch2", "", m[1].str(), file, relPath, lineNo});
        }
    }
    return out;
}

std::vector<DiscoveredTestCase> TestFrameworkAdapter::discoverWorkspace(
    const std::filesystem::path& workspaceRoot,
    const std::vector<std::filesystem::path>& files,
    zd::resolver::OperationCoordinator& coordinator,
    zd::events::EventHub* pulse) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return {};

    std::vector<DiscoveredTestCase> out;
    std::error_code ec;
    for (const auto& fp : files) {
        if (!isTestSource(fp)) continue;
        const std::string g = fp.generic_string();
        if (g.find("/third_party/") != std::string::npos) continue;
        std::ifstream in(fp, std::ios::binary);
        if (!in) continue;
        std::ostringstream ss;
        ss << in.rdbuf();
        const std::string rel = workspaceRoot.empty()
                                    ? fp.filename().string()
                                    : std::filesystem::relative(fp, workspaceRoot, ec).generic_string();
        auto found = scanText(ss.str(), fp.string(), rel);
        out.insert(out.end(), std::make_move_iterator(found.begin()), std::make_move_iterator(found.end()));
    }
    coordinator.release(lease);

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.test_adapters";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "TESTS_DISCOVERED";
        ev.title = "Discovered " + std::to_string(out.size()) + " GTest/Catch2/doctest case(s)";
        ev.dedupKey = "ext.test_adapters.scan";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return out;
}

} // namespace zd::extensions
