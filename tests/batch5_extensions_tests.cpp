// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "events/event_hub.hpp"
#include "extensions/actions_studio.hpp"
#include "extensions/binary_size_analyzer.hpp"
#include "extensions/clipboard_ring.hpp"
#include "extensions/cmake_graph.hpp"
#include "extensions/extension_manager.hpp"
#include "extensions/format_studio.hpp"
#include "extensions/project_health.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"
#include "toolchains/inventory.hpp"

#include <filesystem>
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

    const auto tmpDir = std::filesystem::temp_directory_path() / "zd_batch5_ext_test";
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

    // 1. Binary Size Analyzer
    BinarySizeAnalyzer bloat;
    bloat.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, BinarySizeAnalyzer::kExtensionId), "bloat manifest registered");
    const std::string nmSample = "00012000 T BigParser::parse()\n00000800 t helper()\n";
    auto brep = BinarySizeAnalyzer::parseNmSizeSort(nmSample, 10, &pulse);
    check(brep.topSymbols.size() == 2 && brep.topSymbols[0].symbol.find("BigParser") != std::string::npos,
          "parses and sorts nm --size-sort symbols");

    // 2. Format Studio
    FormatStudio fs;
    fs.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, FormatStudio::kExtensionId), "format studio manifest registered");
    ClangFormatConfig cfg;
    cfg.basedOnStyle = "Google";
    cfg.indentWidth = 2;
    cfg.columnLimit = 100;
    const std::string yaml = FormatStudio::toYaml(cfg);
    ClangFormatConfig parsed;
    check(FormatStudio::fromYaml(yaml, parsed) && parsed.basedOnStyle == "Google" && parsed.indentWidth == 2,
          "clang-format YAML round-trip");
    check(fs.saveClangFormat(tmpDir, cfg, pres, coord, pulse, &err), "saves .clang-format atomically");

    // 3. CMake Graph Inspector
    CMakeGraphInspector cg;
    cg.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, CMakeGraphInspector::kExtensionId), "cmake graph manifest registered");
    const std::string cm =
        "add_subdirectory(third_party/ned)\n"
        "add_library(zd_core STATIC a.cpp)\n"
        "add_executable(ZeroDeaths main.cpp)\n"
        "target_link_libraries(ZeroDeaths PRIVATE zd_core)\n";
    auto crep = CMakeGraphInspector::parseCMakeLists(cm);
    check(crep.subdirectories.size() == 1 && crep.targets.size() == 2,
          "parses CMake targets and subdirs");

    // 4. Clipboard Ring
    ClipboardRing cr;
    cr.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, ClipboardRing::kExtensionId), "clipboard ring manifest registered");
    check(cr.push("first snippet", &coord, &pulse), "pushes first item");
    check(cr.push("second snippet", &coord, &pulse), "pushes second item");
    check(!cr.push("second snippet", &coord, &pulse), "deduplicates top item");
    cr.togglePin(1);
    cr.clearUnpinned();
    check(cr.items().size() == 1 && cr.items()[0].text == "first snippet", "preserves pinned item on clear");

    // 5. Project Health Audit
    ProjectHealthAudit ha;
    ha.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, ProjectHealthAudit::kExtensionId), "health audit manifest registered");
    HealthInputs cleanIn{31, true, 0, 0, 0, 0, 14, 14, 0, 0, 0};
    auto hOk = ProjectHealthAudit::evaluate(cleanIn, &pulse);
    check(hOk.score == 100 && hOk.grade == 'A', "clean project gets Grade A (100)");
    HealthInputs badIn{31, false, 2, 3, 2, 5, 10, 14, 4, 2, 3};
    auto hBad = ProjectHealthAudit::evaluate(badIn, &pulse);
    check(hBad.score < 60 && hBad.grade == 'F', "broken project drops below Grade D");

    // 6. GitHub Actions Studio (`zd.vcs.actions`) + ToolchainInventory gh detection
    ActionsStudio actions;
    actions.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, ActionsStudio::kExtensionId), "actions studio manifest registered");

    const std::string runsJson =
        R"([{"databaseId":42,"workflowName":"CI","displayTitle":"fix build","status":"completed","conclusion":"failure","headBranch":"master","headSha":"abcdef1234","event":"push","createdAt":"2026-12-26T04:14:18Z","updatedAt":"2026-12-26T04:27:22Z","url":"https://github.com/a/b/actions/runs/42"}])";
    std::vector<WorkflowRun> runs;
    check(ActionsStudio::parseRunsJson(runsJson, runs, &err) && runs.size() == 1, "parses gh run list JSON");
    check(runs[0].databaseId == 42 && runs[0].isFailed() && !runs[0].isActive(), "detects failed run state");

    const std::string jobsJson =
        R"({"status":"completed","conclusion":"failure","url":"https://github.com/a/b/actions/runs/42","jobs":[{"databaseId":99,"name":"build","status":"completed","conclusion":"failure","startedAt":"2026-12-26T04:14:20Z","completedAt":"2026-12-26T04:27:21Z","url":"https://github.com/a/b/job/99","steps":[{"number":1,"name":"Checkout","status":"completed","conclusion":"success","startedAt":"2026-12-26T04:14:21Z","completedAt":"2026-12-26T04:14:25Z"},{"number":2,"name":"Test","status":"completed","conclusion":"failure","startedAt":"2026-12-26T04:27:00Z","completedAt":"2026-12-26T04:27:20Z"}]}]})";
    std::vector<WorkflowJob> jobs;
    std::string jStatus, jConc, jUrl;
    check(ActionsStudio::parseRunJobsJson(jobsJson, jobs, &jStatus, &jConc, &jUrl, &err) &&
              jobs.size() == 1 && jobs[0].steps.size() == 2 && jobs[0].steps[1].conclusion == "failure",
          "parses gh run view jobs & steps JSON");
    check(ActionsStudio::formatDuration("2026-12-26T04:14:20Z", "2026-12-26T04:27:21Z") == "13m 1s",
          "formats ISO-8601 job duration");

    auto winArgs = zd::toolchains::ToolchainInventory::silentInstallArgs("gh", "winget");
    check(!winArgs.empty() && winArgs[0] == "install", "silent winget install args generated for gh");
    inv.scan();
    check(inv.findTool("gh") != nullptr, "ToolchainInventory reports gh tool entry");

    // Full Resolve graph check
    auto plan = foundry.analyzeConflicts(inv);
    check(plan.valid, "Resolve produces conflict-free plan with all Batch 5 + Actions extensions");
    check(pulse.sessionLogEntryCount() >= 8, "Pulse session log received events from Batch 5 extensions");

    std::filesystem::remove_all(tmpDir, ec);
    std::cout << "[batch5_extensions_tests] " << (gChecks - gFailures) << "/" << gChecks << " passed\n";
    return gFailures == 0 ? 0 : 1;
}
