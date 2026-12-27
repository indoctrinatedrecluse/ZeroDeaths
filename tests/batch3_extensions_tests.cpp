// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "events/event_hub.hpp"
#include "extensions/breadcrumbs.hpp"
#include "extensions/extension_manager.hpp"
#include "extensions/file_timeline.hpp"
#include "extensions/layout_presets.hpp"
#include "extensions/package_bridge.hpp"
#include "extensions/regex_lab.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"
#include "toolchains/inventory.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>

namespace {

int gChecks = 0;
int gFailures = 0;

void check(bool cond, const char* msg) {
    ++gChecks;
    if (!cond) {
        std::cerr << "FAIL: " << msg << "\n";
        ++gFailures;
    }
}

bool hasEnabledManifest(const zd::extensions::ExtensionManager& foundry, const char* id) {
    for (const auto& m : foundry.manifests()) {
        if (m.id == id && m.state == zd::extensions::LifecycleState::Enabled) return true;
    }
    return false;
}

} // namespace

int main() {
    using namespace zd::extensions;

    const auto tmpDir = std::filesystem::temp_directory_path() / "zd_batch3_ext_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    zd::events::EventHub pulse;
    zd::toolchains::ToolchainInventory inv;
    ExtensionManager foundry;
    foundry.registerBuiltinManifests();
    zd::resolver::OperationCoordinator coord;
    zd::preservation::PreservationService pres(tmpDir / "history");
    std::string err;

    // 1. Breadcrumbs
    BreadcrumbsExtension bc;
    bc.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, BreadcrumbsExtension::kExtensionId), "breadcrumbs manifest registered");
    std::vector<zd::cpp::OutlineSymbol> outline = {{"App", "class", 3}, {"run", "function", 12}};
    auto trail = BreadcrumbsExtension::buildTrail("D:/repo", "D:/repo/src/main.cpp", outline, 15);
    check(trail.pathSegments.size() == 2 && trail.activeSymbol == "run", "breadcrumbs resolves path and symbol");

    // 2. Regex Lab
    RegexLab rx;
    rx.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, RegexLab::kExtensionId), "regexlab manifest registered");
    auto good = RegexLab::evaluate(R"((\w+)=(\d+))", "a=1 b=2", "$1:$2", true, &coord, &pulse);
    check(good.valid && good.matches.size() == 2 && good.replaced == "a:1 b:2", "regex lab matches and replaces");
    auto bad = RegexLab::evaluate("[unclosed", "abc", "", true, &coord, &pulse);
    check(!bad.valid && !bad.error.empty(), "regex lab reports invalid pattern");
    auto redos = RegexLab::evaluate("(a+)+$", std::string(64, 'a') + "!", "", true, &coord, &pulse);
    check(!redos.valid && redos.error.find("nested quantifiers") != std::string::npos,
          "regex lab rejects nested-quantifier catastrophic backtracking pattern");
    auto tooLong = RegexLab::evaluate(std::string(513, 'a'), "abc", "", true, &coord, &pulse);
    check(!tooLong.valid && tooLong.error.find("safety limits") != std::string::npos,
          "regex lab rejects oversized pattern");

    // 3. Layout Presets
    LayoutPresetManager lp;
    lp.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, LayoutPresetManager::kExtensionId), "layouts manifest registered");
    check(lp.all().size() >= 5, "layouts seeds built-ins");
    LayoutPreset custom{"", "Wide Debug", true, true, 380.0f, 260.0f, 4, 4, false};
    check(lp.upsertPreset(custom, coord, pulse, &err), "upsert custom layout");
    check(lp.saveToFile(tmpDir / "layouts.json", pres, coord, pulse, &err), "layouts saved");
    LayoutPresetManager lpLoaded;
    lpLoaded.seedBuiltins();
    check(lpLoaded.loadFromFile(tmpDir / "layouts.json", &pulse) && lpLoaded.all().size() >= 6,
          "layouts round-trip");

    // 4. File Timeline
    FileTimeline tl;
    tl.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, FileTimeline::kExtensionId), "timeline manifest registered");
    const std::string gitLog = "abc123\x1f" "Alice\x1f" "2026-12-26\x1f" "Fix splitter\n"
                               "def456\x1f" "Bob\x1f" "2026-12-25\x1f" "Init repo\n";
    auto entries = FileTimeline::parseGitLogOutput(gitLog);
    check(entries.size() == 2 && entries[0].commitId == "abc123" && entries[1].author == "Bob",
          "timeline parses git log output");

    // 5. Package Bridge
    PackageBridge pkg;
    pkg.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, PackageBridge::kExtensionId), "package bridge manifest registered");
    auto vDeps = PackageBridge::parseVcpkgJson(
        R"({"dependencies": ["zlib", {"name": "fmt", "version>=": "10.2.1"}]})", "vcpkg.json");
    check(vDeps.size() == 2 && vDeps[1].name == "fmt" && vDeps[1].version == "10.2.1",
          "parses vcpkg.json dependencies");
    auto cDeps = PackageBridge::parseConanfileTxt("[requires]\nspdlog/1.14.1\n# comment\n[generators]\nCMakeDeps\n",
                                                  "conanfile.txt");
    check(cDeps.size() == 1 && cDeps[0].name == "spdlog" && cDeps[0].version == "1.14.1",
          "parses conanfile.txt [requires]");
    auto malformedDeps = PackageBridge::parseVcpkgJson(
        R"({"dependencies": [{"name": 123, "version>=": true}, {"name": "ok", "version>=": 7}, 42, null, "zlib"]})",
        "vcpkg.json");
    check(malformedDeps.size() == 2 && malformedDeps[0].name == "ok" && malformedDeps[0].version.empty() &&
              malformedDeps[1].name == "zlib",
          "vcpkg.json parser safely skips wrong-typed fields without throwing");
    auto garbageDeps = PackageBridge::parseVcpkgJson("{not json", "vcpkg.json");
    check(garbageDeps.empty(), "malformed vcpkg.json yields empty dependency list");
    {
        std::ofstream out(tmpDir / "vcpkg.json");
        out << R"({"dependencies": ["gtest"]})";
    }
    auto rep = pkg.discover(tmpDir, coord, &pulse);
    check(rep.manifestFiles.size() == 1 && rep.dependencies.size() == 1, "discovers workspace vcpkg.json");

    // Full Resolve graph check
    auto plan = foundry.analyzeConflicts(inv);
    check(plan.valid, "Resolve produces conflict-free plan with all Batch 3 extensions");
    check(pulse.sessionLogEntryCount() >= 8, "Pulse session log received events from Batch 3 extensions");

    std::filesystem::remove_all(tmpDir, ec);
    std::cout << "[batch3_extensions_tests] " << (gChecks - gFailures) << "/" << gChecks << " passed\n";
    return gFailures == 0 ? 0 : 1;
}
