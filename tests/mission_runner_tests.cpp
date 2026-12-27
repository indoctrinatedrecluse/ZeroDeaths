// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/mission_runner.hpp"

#include <filesystem>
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
    MissionRunner runner;

    // 1. Foundry / Resolve / Pulse contract
    runner.registerWithIde(extMgr, &pulse);
    const auto plan = extMgr.analyzeConflicts(zd::toolchains::ToolchainInventory{}, {});
    check(plan.valid, "Resolve plan stays valid with zd.ai.missions registered");
    check(pulse.sessionLogEntryCount() >= 1, "Pulse session log records mission runner registration event");

    // 2. Safe worktree path enforcement
    const std::filesystem::path wt = std::filesystem::temp_directory_path() / "zd_wt_test";
    std::filesystem::path out;
    check(MissionRunner::resolveSafeWorktreePath(wt, "src/main.cpp", out), "Allows relative path");
    check(!MissionRunner::resolveSafeWorktreePath(wt, "../escape.cpp", out), "Blocks .. traversal");
    check(!MissionRunner::resolveSafeWorktreePath(wt, "C:/Windows/win.ini", out), "Blocks absolute path");

    // 3. Edit block & JSON parsing
    const std::string blockOut =
        "<<<FILE:src/foo.cpp>>>\nint foo() { return 42; }\n<<<END>>>\n"
        "<<<FILE:src/foo.hpp>>>\nint foo();\n<<<END>>>\n";
    const auto edits = MissionRunner::parseModelEdits(blockOut);
    check(edits.size() == 2 && edits[0].relPath == "src/foo.cpp", "Parses delimited edit blocks");
    check(edits[0].content == "int foo() { return 42; }", "Extracts exact block content");

    const std::string jsonOut = R"(```json
{"edits":[{"path":"a.cpp","content":"int a=1;"}]}
```)";
    const auto jEdits = MissionRunner::parseModelEdits(jsonOut);
    check(jEdits.size() == 1 && jEdits[0].relPath == "a.cpp" && jEdits[0].content == "int a=1;",
          "Parses JSON fallback edits inside code fence");

    // 4. Enqueue, prompt assembly, persistence round-trip
    const auto id = runner.enqueueMission("Fix bug", "Return 42 from foo()", "ollama", "qwen", 4, &pulse);
    MissionRecord rec;
    check(runner.findMission(id, rec) && rec.status == MissionStatus::Queued, "Mission starts Queued");
    zd::build::CompilerDiagnostic d;
    d.file = "src/foo.cpp";
    d.line = 1;
    d.column = 1;
    d.severity = "error";
    d.code = "C2065";
    d.message = "undeclared";
    zd::quality::TestCaseResult tr;
    tr.name = "foo_test";
    tr.passed = false;
    tr.timeSeconds = 0.01;
    tr.failureMessage = "expected 42";
    const std::string prompt = MissionRunner::buildMissionPrompt(
        rec, {{"src/foo.cpp", "int foo() { return 0; }"}}, {d}, {tr}, "");
    check(prompt.find("undeclared") != std::string::npos && prompt.find("foo_test") != std::string::npos,
          "Repair prompt embeds build errors & failing tests");

    const auto tmpDir = std::filesystem::temp_directory_path() / "zd_missions_store_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    zd::preservation::PreservationService pres(tmpDir / ".wal");
    std::string err;
    check(runner.saveToFile(tmpDir / "missions.json", pres, coord, &pulse, &err),
          "Atomic WAL save succeeds");

    MissionRunner loaded;
    check(loaded.loadFromFile(tmpDir / "missions.json"), "Loads saved missions.json");
    MissionRecord lrec;
    check(loaded.findMission(id, lrec) && lrec.title == "Fix bug" && lrec.maxRepairRounds == 4,
          "Persistence round-trip preserves mission metadata");

    std::filesystem::remove_all(tmpDir, ec);
    std::cout << "mission_runner_tests: " << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
