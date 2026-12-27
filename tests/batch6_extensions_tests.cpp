// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "events/event_hub.hpp"
#include "extensions/bench_tracker.hpp"
#include "extensions/code_minimap.hpp"
#include "extensions/dep_matrix.hpp"
#include "extensions/extension_manager.hpp"
#include "extensions/git_heatmap.hpp"
#include "extensions/issues_tracker.hpp"
#include "extensions/log_viewer.hpp"
#include "extensions/pr_studio.hpp"
#include "extensions/rest_client.hpp"
#include "extensions/symbol_inspector.hpp"
#include "extensions/workspace_hud.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"
#include "toolchains/inventory.hpp"

#include <cstdint>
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

    const auto tmpDir = std::filesystem::temp_directory_path() / "zd_batch6_ext_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    zd::events::EventHub pulse;
    zd::toolchains::ToolchainInventory inv;
    inv.scan();
    ExtensionManager foundry;
    foundry.registerBuiltinManifests();
    zd::resolver::OperationCoordinator coord;
    zd::preservation::PreservationService pres(tmpDir / "history");
    std::string err;

    // 1. PR Studio
    PrStudio prs;
    prs.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, PrStudio::kExtensionId), "PR Studio registered");
    const std::string prJson =
        R"([{"number":7,"title":"Fix leak","author":{"login":"dev"},"state":"OPEN","headRefName":"fix/leak","baseRefName":"master","url":"https://github.com/a/b/pull/7","body":"hi","reviewDecision":"APPROVED","isDraft":false,"additions":12,"deletions":3,"changedFiles":2,"statusCheckRollup":[{"status":"COMPLETED","conclusion":"SUCCESS"},{"status":"COMPLETED","conclusion":"FAILURE"}]}])";
    std::vector<PullRequestItem> prItems;
    check(PrStudio::parsePrListJson(prJson, prItems, &err) && prItems.size() == 1 &&
              prItems[0].checksPassed == 1 && prItems[0].checksFailed == 1 && prItems[0].author == "dev",
          "PR JSON parser extracts checks and author");

    // 2. Issues Tracker
    IssuesTracker issues;
    issues.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, IssuesTracker::kExtensionId), "Issues Tracker registered");
    const std::string issJson =
        R"([{"number":15,"title":"Add REST Lab!","author":{"login":"alice"},"state":"OPEN","url":"https://github.com/a/b/issues/15","body":"desc","createdAt":"2026-12-26T00:00:00Z","labels":[{"name":"enhancement"}],"comments":[{},{}]}])";
    std::vector<GitHubIssue> issItems;
    check(IssuesTracker::parseIssuesJson(issJson, issItems, &err) && issItems.size() == 1 &&
              issItems[0].labels.size() == 1 && issItems[0].commentCount == 2,
          "Issues JSON parser extracts labels and comments");
    check(IssuesTracker::suggestBranchName(15, "Add REST Lab!") == "issue/15-add-rest-lab",
          "Issues branch slug generator works");

    // 3. Symbol Inspector (PE + ELF + nm)
    SymbolInspector syms;
    syms.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, SymbolInspector::kExtensionId), "Symbol Inspector registered");
    std::vector<std::uint8_t> elf(64, 0);
    elf[0] = 0x7F; elf[1] = 'E'; elf[2] = 'L'; elf[3] = 'F'; elf[4] = 2; elf[18] = 62;
    auto elfRep = SymbolInspector::parseBinaryBytes(elf, "test.elf");
    check(elfRep.ok && elfRep.format == "ELF" && elfRep.is64Bit, "parses ELF64 header");
    auto nmSyms = SymbolInspector::parseNmSymbols("0000000000001000 T foo::bar()\n0000000000001100 t helper\n");
    check(nmSyms.size() == 2 && nmSyms[0].address == 0x1000, "parses llvm-nm symbols");

    // 4. Bench Tracker
    BenchTracker bt;
    bt.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, BenchTracker::kExtensionId), "Bench Tracker registered");
    bt.recordSample("build_release", "build", 1000.0, &pulse);
    bt.recordSample("build_release", "build", 1250.0, &pulse);
    auto deltas = bt.computeDeltas(10.0);
    check(deltas.size() == 1 && deltas[0].regressed && deltas[0].deltaPct > 20.0,
          "detects +25% build regression");
    const std::string gbm = R"({"benchmarks":[{"name":"BM_Hash","real_time":500.0,"time_unit":"us"}]})";
    check(bt.importGoogleBenchmarkJson(gbm, &pulse) == 1, "imports Google Benchmark JSON");
    check(bt.saveToFile(tmpDir / "bench.json", pres, coord, pulse, &err), "saves bench history atomically");
    BenchTracker btLoaded;
    check(btLoaded.loadFromFile(tmpDir / "bench.json", &pulse) && btLoaded.samples().size() == 3,
          "bench history round-trip");

    // 5. REST Client
    RestClient rc;
    rc.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, RestClient::kExtensionId), "REST Client registered");
    check(RestClient::parseHeadersText("Accept: application/json\nX-Test: 1\n").size() == 2,
          "parses HTTP headers text");
    check(RestClient::prettyPrintIfJson("{\"a\":1}").find('\n') != std::string::npos,
          "pretty-prints JSON response");
    check(rc.upsertRequest({"", "GitHub", "GET", "https://api.github.com", "", ""}, coord, pulse, &err),
          "saves REST request under lease");
    check(rc.saveToFile(tmpDir / "rest.json", pres, coord, pulse, &err), "saves REST collection atomically");
    RestClient rcLoaded;
    check(rcLoaded.loadFromFile(tmpDir / "rest.json", &pulse) && rcLoaded.collection().size() == 1,
          "REST collection round-trip");

    // 6. Code Minimap
    CodeMinimap mm;
    mm.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, CodeMinimap::kExtensionId), "Code Minimap registered");
    auto snap = CodeMinimap::analyzeText("// comment\n// TODO: fix\nvoid run() {\n    int x = 1;\n}\n", "a.cpp");
    check(snap.totalLines == 5 && snap.commentLines == 1 && snap.todoLines == 1 && snap.codeLines == 3,
          "minimap classifies code/comment/TODO lines");

    // 7. Git Heatmap
    GitHeatmap hm;
    hm.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, GitHeatmap::kExtensionId), "Git Heatmap registered");
    const std::string logRaw =
        "@@ZD@@Alice\x1f" "2026-12-26\n10\t2\tsrc/main.cpp\n5\t1\tREADME.md\n"
        "@@ZD@@Bob\x1f" "2026-12-25\n3\t3\tsrc/main.cpp\n";
    auto hrep = GitHeatmap::parseGitLogNumstat(logRaw, "2026-12-26");
    check(hrep.ok && hrep.totalCommits == 2 && hrep.hotspots[0].path == "src/main.cpp" &&
              hrep.hotspots[0].commits == 2 && hrep.dailyCommits[83] == 1 && hrep.dailyCommits[82] == 1,
          "heatmap parses numstat hotspots and 84-day buckets");

    // 8. Dependency Matrix
    DepMatrixAnalyzer dm;
    dm.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, DepMatrixAnalyzer::kExtensionId), "Dependency Matrix registered");
    auto drep = DepMatrixAnalyzer::buildFromSources({
        {"a.hpp", "#include \"b.hpp\"\n"},
        {"b.hpp", "#include \"a.hpp\"\n"},
        {"c.cpp", "#include \"a.hpp\"\n"},
    });
    check(drep.modules.size() == 3 && drep.totalEdges == 3 && drep.cyclicPairs.size() == 1,
          "dep matrix detects include edges and cyclic pair");

    // 9. Log Viewer
    LogViewer lv;
    lv.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, LogViewer::kExtensionId), "Log Viewer registered");
    const std::string logTxt =
        "{\"severity\":\"error\",\"source\":\"build\",\"title\":\"boom\"}\n"
        "WARN: low disk\n"
        "INFO started\n";
    auto lres = LogViewer::parseText(logTxt, "test.jsonl");
    check(lres.ok && lres.rows.size() == 3 && lres.errorCount == 1 && lres.warnCount == 1 &&
              lres.infoCount == 1 && lres.rows[0].isJson,
          "log viewer parses JSONL and plain log levels");

    // 10. Workspace HUD
    WorkspaceHud hud;
    hud.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, WorkspaceHud::kExtensionId), "Workspace HUD registered");
    check(WorkspaceHud::classifyLanguage("foo.cpp") == "C++" &&
              WorkspaceHud::classifyLanguage("lib.rs") == "Rust",
          "HUD classifies languages");
    check(WorkspaceHud::formatBytes(2048).find("KB") != std::string::npos, "HUD formats bytes");
    {
        std::ofstream sample(tmpDir / "hello.cpp");
        sample << "int main() {\n return 0;\n}\n";
    }
    auto wrep = hud.scanWorkspace(tmpDir, coord, &pulse);
    check(wrep.ok && wrep.totalFiles >= 1 && wrep.totalLoc >= 3, "HUD scans real workspace files and LOC");

    // Resolve full graph check with all 10 new extensions enabled
    auto plan = foundry.analyzeConflicts(inv);
    check(plan.valid, "Resolve produces conflict-free plan with all Batch 6 extensions");
    check(pulse.sessionLogEntryCount() >= 12, "Pulse session log received lifecycle & action events");

    std::filesystem::remove_all(tmpDir, ec);
    std::cout << "[batch6_extensions_tests] " << (gChecks - gFailures) << "/" << gChecks << " passed\n";
    return gFailures == 0 ? 0 : 1;
}
