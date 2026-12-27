// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "events/event_hub.hpp"
#include "extensions/abi_guard.hpp"
#include "extensions/build_matrix.hpp"
#include "extensions/coverage.hpp"
#include "extensions/extension_manager.hpp"
#include "extensions/fuzz_lab.hpp"
#include "extensions/merge_resolver.hpp"
#include "extensions/preprocessor.hpp"
#include "extensions/static_analysis.hpp"
#include "extensions/triage.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"
#include "toolchains/inventory.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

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

void writeFile(const std::filesystem::path& p, const std::string& text) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out << text;
}

} // namespace

int main() {
    using namespace zd::extensions;

    const auto tmpDir = std::filesystem::temp_directory_path() / "zd_batch7_ext_test";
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

    // ------------------------------------------------------------------
    // 1. Static Analysis Studio
    // ------------------------------------------------------------------
    StaticAnalysisStudio sa;
    sa.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, StaticAnalysisStudio::kExtensionId), "Static Analysis registered");

    const std::string tidyOut =
        "C:\\src\\main.cpp:10:5: warning: use nullptr [modernize-use-nullptr]\n"
        "C:\\src\\main.cpp:12:1: error: suspicious branch [bugprone-branch-clone]\n";
    auto findings = StaticAnalysisStudio::parseClangTidyOutput(tidyOut);
    check(findings.size() == 2 && findings[0].line == 10 && findings[0].column == 5 &&
              findings[0].severity == "warning" && findings[0].check == "modernize-use-nullptr" &&
              findings[1].severity == "error",
          "clang-tidy output parsed with file/line/column/check");

    const std::string cppOut =
        "src/util.cpp:7:3: style: Unused variable: tmp [unusedVariable]\n"
        "src/util.cpp:20:1: warning: Null pointer dereference [nullPointer]\n";
    auto cppFindings = StaticAnalysisStudio::parseCppcheckOutput(cppOut);
    check(cppFindings.size() == 2 && cppFindings[0].line == 7 && cppFindings[1].line == 20,
          "cppcheck output parsed");

    const std::string fixesYaml =
        "---\n"
        "MainSourceFile: 'x/main.cpp'\n"
        "Replacements:\n"
        "  - FilePath: 'fix_target.cpp'\n"
        "    Offset: 10\n"
        "    Length: 3\n"
        "    ReplacementText: 'long'\n"
        "...\n";
    std::string parseErr;
    auto reps = StaticAnalysisStudio::parseExportFixesYaml(fixesYaml, &parseErr);
    check(parseErr.empty() && reps.size() == 1 && reps[0].offset == 10 && reps[0].length == 3 &&
              reps[0].replacement == "long",
          "clang-tidy export-fixes YAML replacement parsed");
    std::string applyErr;
    const std::string applied = StaticAnalysisStudio::applyReplacements(
        "0123456789abcdef", reps, &applyErr);
    check(applyErr.empty() && applied == "0123456789longdef",
          "export-fixes replacement applied to source text");

    const auto saFile = tmpDir / "fix_target.cpp";
    writeFile(saFile, "0123456789abcdef\n");
    auto fixPreview = StaticAnalysisStudio::previewFix(saFile, reps);
    check(fixPreview.ok && fixPreview.appliedReplacements == 1 &&
              fixPreview.modified.find("0123456789longdef") != std::string::npos &&
              fixPreview.unifiedPreview.find("longdef") != std::string::npos,
          "fix preview builds unified diff");
    check(StaticAnalysisStudio::applyFixesToFile(saFile, reps, pres, coord, &pulse, &err),
          "applyFixesToFile saves atomically under lease");
    {
        std::ifstream in(saFile);
        std::string line;
        std::getline(in, line);
        check(line.find("longdef") != std::string::npos, "applied fix persisted to disk");
    }
    check(coord.activeLeaseCount() == 0, "Static Analysis releases leases");

    // ------------------------------------------------------------------
    // 2. Coverage Runner & Diff Coverage
    // ------------------------------------------------------------------
    CoverageStudio cov;
    cov.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, CoverageStudio::kExtensionId), "Coverage Studio registered");

    const std::string lcov =
        "SF:src/a.cpp\n"
        "FN:1,foo\n"
        "FNDA:2,foo\n"
        "FN:5,bar\n"
        "FNDA:0,bar\n"
        "FNF:2\n"
        "FNH:1\n"
        "DA:1,2\n"
        "DA:2,0\n"
        "DA:3,1\n"
        "BRDA:1,0,0,1\n"
        "BRDA:1,0,1,0\n"
        "BRF:2\n"
        "BRH:1\n"
        "LF:3\n"
        "LH:2\n"
        "end_of_record\n";
    auto covReport = CoverageStudio::parseLcovInfo(lcov);
    check(covReport.files.size() == 1 && covReport.linesTotal == 3 && covReport.linesCovered == 2 &&
              covReport.branchesTotal == 2 && covReport.branchesCovered == 1 &&
              covReport.functionsTotal == 2 && covReport.functionsCovered == 1,
          "lcov report parsed into totals");
    auto uncoveredFns = CoverageStudio::uncoveredFunctions(covReport.files[0]);
    check(uncoveredFns.size() == 1 && uncoveredFns[0].find("bar") != std::string::npos,
          "uncovered function ranking finds bar");

    const std::string diffText =
        "diff --git a/src/a.cpp b/src/a.cpp\n"
        "--- a/src/a.cpp\n"
        "+++ b/src/a.cpp\n"
        "@@ -1,0 +2,2 @@\n"
        "+int added = 1;\n"
        "+int covered = 2;\n";
    auto changed = CoverageStudio::parseChangedLinesFromDiff(diffText);
    check(changed.size() == 2 && changed[0].file == "src/a.cpp" && changed[0].line == 2 &&
              changed[1].line == 3,
          "unified diff parsed into changed new lines");
    auto diffCov = CoverageStudio::computeDiffCoverage(covReport, changed);
    check(diffCov.totalChanged == 2 && diffCov.coveredChanged == 1 && diffCov.uncovered.size() == 1 &&
              diffCov.uncovered[0].line == 2,
          "diff coverage computed from parsed report");
    const auto covJson = tmpDir / "coverage.json";
    check(cov.exportReportJson(covJson, covReport, &diffCov, pres, coord, &pulse, &err),
          "coverage report JSON exported atomically");

    const auto covLcovFile = tmpDir / "report.info";
    writeFile(covLcovFile, lcov);
    auto loadedCov = cov.loadReportFile(covLcovFile, coord, &pulse, 0);
    check(loadedCov.ok && loadedCov.format == "lcov" && loadedCov.files.size() == 1,
          "loadReportFile reads lcov under shared lease");
    check(coord.activeLeaseCount() == 0, "Coverage Studio releases leases");

    // ------------------------------------------------------------------
    // 3. ABI & Public API Compatibility Checker
    // ------------------------------------------------------------------
    AbiGuard abi;
    abi.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, AbiGuard::kExtensionId), "ABI Guard registered");

    const auto h1 = tmpDir / "api_v1.hpp";
    const auto h2 = tmpDir / "api_v2.hpp";
    writeFile(h1, "struct PublicApi {\n    int a;\n    int b;\n};\n");
    writeFile(h2, "struct PublicApi {\n    int a;\n    long long b;\n    int c;\n};\n");
    const std::string symDump1 = "0000000000001000 T foo\n0000000000001010 T bar\n";
    const std::string symDump2 = "0000000000001000 T foo\n0000000000001010 T baz\n";
    auto symbols = AbiGuard::parseExportedSymbols(symDump1);
    check(symbols.size() == 2 && symbols[0] == "bar" && symbols[1] == "foo",
          "nm-style exported symbols parsed and sorted");
    auto baseSnap = AbiGuard::capture({h1}, symDump1, "v1");
    auto curSnap = AbiGuard::capture({h2}, symDump2, "v2");
    check(baseSnap.ok && curSnap.ok && !baseSnap.structs.empty(),
          "ABI snapshot captures headers and symbols");
    auto comparison = abi.compareAndNotify(baseSnap, curSnap, &pulse);
    check(comparison.breaking >= 2 && comparison.findings.size() >= 2,
          "ABI comparison flags removed symbol and changed struct layout");
    bool sawAbiBreak = false;
    for (const auto& ev : pulse.events()) {
        if (ev.code == "ABI_BREAKING_CHANGES" && ev.source == "ext.abi_guard") sawAbiBreak = true;
    }
    check(sawAbiBreak, "ABI comparison routed breaking-change issue to Pulse");

    const auto baselineJson = tmpDir / "abi_baseline.json";
    check(abi.saveBaseline(baselineJson, baseSnap, pres, coord, &pulse, &err),
          "ABI baseline saved atomically");
    AbiSnapshot loadedSnap;
    check(abi.loadBaseline(baselineJson, loadedSnap, coord, &pulse, &err) && loadedSnap.ok &&
              loadedSnap.symbols == baseSnap.symbols && loadedSnap.structs.size() == baseSnap.structs.size(),
          "ABI baseline JSON round-trips");
    const auto abiMd = tmpDir / "abi_report.md";
    check(abi.exportReport(abiMd, comparison, "v1", "v2", pres, coord, &pulse, &err),
          "ABI markdown report exported");
    check(coord.activeLeaseCount() == 0, "ABI Guard releases leases");

    // ------------------------------------------------------------------
    // 4. Preprocessor & Macro Expansion Explorer
    // ------------------------------------------------------------------
    PreprocessorExplorer pp;
    pp.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, PreprocessorExplorer::kExtensionId), "Preprocessor Explorer registered");

    const std::string ppSource =
        "#define FEATURE 1\n"
        "#define SQUARE(x) ((x)*(x))\n"
        "#if FEATURE\n"
        "int a = SQUARE(3);\n"
        "#else\n"
        "int a = 0;\n"
        "#endif\n";
    auto ppAnalysis = PreprocessorExplorer::analyzeSource(ppSource, "sample.cpp");
    check(ppAnalysis.macros.size() == 2 && ppAnalysis.conditionals.size() == 3 &&
              ppAnalysis.activeConditionals >= 2,
          "preprocessor analyzes macros and active #if branches");
    check(PreprocessorExplorer::evaluateCondition("FEATURE && !MISSING", {{"FEATURE", "1"}}) &&
              !PreprocessorExplorer::evaluateCondition("FEATURE > 2", {{"FEATURE", "1"}}),
          "preprocessor expression precedence and recursion work");
    const std::string expanded = PreprocessorExplorer::expandMacros(ppSource);
    check(expanded.find("((3)*(3))") != std::string::npos &&
              expanded.find("int a = 0") == std::string::npos,
          "expandMacros expands function-like macro in active branch");
    auto trace = PreprocessorExplorer::traceExpansions(ppSource);
    check(!trace.empty(), "traceExpansions records macro trace");
    auto matrix = PreprocessorExplorer::buildConfigMatrix({{"sample.cpp", ppSource}});
    check(matrix.size() == 1 && matrix[0].macroCount == 2 && matrix[0].activeConditionalCount >= 1,
          "config matrix summarizes per-TU macro/conditional state");

    const auto ppFile = tmpDir / "sample.cpp";
    writeFile(ppFile, ppSource);
    auto ppFileAnalysis = pp.analyzeFile(ppFile, {}, coord, &pulse);
    check(ppFileAnalysis.macros.size() == 2 && ppFileAnalysis.warnings.empty(),
          "analyzeFile runs under shared lease and reports macros");
    check(coord.activeLeaseCount() == 0, "Preprocessor Explorer releases leases");

    // ------------------------------------------------------------------
    // 5. LibFuzzer/AFL Harness & Corpus Manager
    // ------------------------------------------------------------------
    FuzzLab fuzz;
    fuzz.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, FuzzLab::kExtensionId), "Fuzz Lab registered");

    const std::string lfHarness = FuzzLab::generateHarness("Parser", "int parse(const uint8_t*, size_t)", "libfuzzer");
    check(lfHarness.find("LLVMFuzzerTestOneInput") != std::string::npos &&
              lfHarness.find("fuzzOneInput_Parser") != std::string::npos,
          "libfuzzer harness scaffold generated");
    const std::string aflHarness = FuzzLab::generateHarness("Parser", "", "afl");
    check(aflHarness.find("int main(") != std::string::npos &&
              aflHarness.find("LLVMFuzzerTestOneInput") == std::string::npos,
          "AFL harness scaffold generated");

    const std::string crashA =
        "==123==ERROR: AddressSanitizer: heap-buffer-overflow on address 0x602000000010\n"
        "    #0 0x4a1234 in parse(char const*, unsigned long) src/parser.cpp:42:9\n";
    const std::string crashB =
        "==456==ERROR: AddressSanitizer: heap-buffer-overflow on address 0x6020000000f0\n"
        "    #0 0x4abcd in parse(char const*, unsigned long) src/parser.cpp:42:9\n";
    const std::string crashC =
        "==789==ERROR: AddressSanitizer: stack-use-after-return on address 0x7f0000000000\n"
        "    #0 0x55aa in other() src/parser.cpp:99:1\n";
    auto deduped = FuzzLab::dedupeCrashTexts({{"a", crashA}, {"b", crashB}, {"c", crashC}});
    check(deduped.size() == 2, "crash dedupe merges identical stacks and keeps distinct one");

    std::string fuzzErr;
    check(fuzz.scaffoldTarget(tmpDir, "parser", "int parse(const uint8_t*, size_t)", "libfuzzer",
                              pres, coord, &pulse, &fuzzErr),
          "scaffoldTarget writes harness and creates corpus");
    check(std::filesystem::is_regular_file(tmpDir / "fuzz" / "parser_fuzz.cpp") &&
              std::filesystem::is_directory(tmpDir / "corpus"),
          "scaffolded harness and corpus exist on disk");
    const auto seedSrc = tmpDir / "seeds";
    writeFile(seedSrc / "seed1", "alpha");
    writeFile(seedSrc / "seed2", "beta");
    int imported = 0;
    check(fuzz.importCorpus(seedSrc, tmpDir / "corpus", pres, coord, &pulse, &imported, &fuzzErr) &&
              imported == 2,
          "importCorpus copies seeds into corpus under lease");
    auto stats = FuzzLab::inspectCorpus(tmpDir / "corpus");
    check(stats.files == 2 && stats.totalBytes == 9, "inspectCorpus reports files and bytes");
    check(coord.activeLeaseCount() == 0, "Fuzz Lab releases leases");

    // ------------------------------------------------------------------
    // 6. Three-Way Merge Conflict Center
    // ------------------------------------------------------------------
    MergeResolver merge;
    merge.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, MergeResolver::kExtensionId), "Merge Resolver registered");

    const std::string conflicted =
        "line1\n"
        "<<<<<<< HEAD\n"
        "ours1\n"
        "=======\n"
        "theirs1\n"
        ">>>>>>> feature\n"
        "line2\n"
        "<<<<<<< HEAD\n"
        "ours2\n"
        "=======\n"
        "theirs2\n"
        ">>>>>>> feature\n"
        "line3\n";
    auto hunks = MergeResolver::inspectText(conflicted);
    check(hunks.size() == 2 && hunks[0].startLine == 2 && hunks[0].oursLines.size() == 1 &&
              hunks[0].theirsLines.size() == 1,
          "conflict markers parsed into hunks");
    int remaining = 0;
    std::string mergeErr;
    const std::string merged = MergeResolver::resolveAll(
        conflicted, {MergeChoice::Ours, MergeChoice::Both}, &remaining, &mergeErr);
    check(remaining == 0 && mergeErr.empty() && merged.find("ours1") != std::string::npos &&
              merged.find("theirs2") != std::string::npos &&
              merged.find("<<<<<<<") == std::string::npos,
          "resolveAll applies Ours and Both choices");
    const std::string partial = MergeResolver::resolveAll(conflicted, {MergeChoice::Ours},
                                                          &remaining, &mergeErr);
    check(remaining == 1 && partial.find("<<<<<<< HEAD") != std::string::npos,
          "resolveAll preserves unresolved hunks and counts remaining");

    const auto mergeFile = tmpDir / "merged.cpp";
    writeFile(mergeFile, conflicted);
    std::string loaded;
    check(merge.loadFile(mergeFile, loaded, coord, &pulse, &mergeErr) && loaded == conflicted,
          "conflicted file loaded under shared lease");
    check(merge.applyResolution(mergeFile, loaded, {MergeChoice::Theirs, MergeChoice::Ours},
                                pres, coord, &pulse, &mergeErr),
          "applyResolution writes WAL-saved resolved file");
    {
        std::ifstream in(mergeFile);
        std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        check(content.find("theirs1") != std::string::npos &&
                  content.find("ours2") != std::string::npos &&
                  content.find("<<<<<<<") == std::string::npos,
              "resolved file on disk matches selected choices");
    }
    check(!merge.applyResolution(mergeFile, loaded, {MergeChoice::Ours, MergeChoice::Ours},
                                 pres, coord, &pulse, &mergeErr) &&
              mergeErr.find("changed on disk") != std::string::npos,
          "applyResolution rejects stale original content");
    auto vcs = merge.detectVcs(tmpDir, coord, &pulse);
    (void)vcs;
    check(coord.activeLeaseCount() == 0, "Merge Resolver releases leases");

    // ------------------------------------------------------------------
    // 7. Build & Toolchain Matrix Dashboard
    // ------------------------------------------------------------------
    BuildMatrixDashboard bm;
    bm.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, BuildMatrixDashboard::kExtensionId), "Build Matrix registered");

    auto presets = BuildMatrixDashboard::defaultPresets();
    check(presets.size() >= 4, "default build matrix presets available");
    check(BuildMatrixDashboard::sanitizerFlags("asan").find("-fsanitize=address") != std::string::npos &&
              BuildMatrixDashboard::sanitizerFlags("asan+ubsan").find("undefined") != std::string::npos,
          "sanitizer flags composed");
    BuildMatrixPreset p1;
    p1.name = "Clang-Debug-ASan";
    p1.compiler = "clang++";
    p1.buildType = "Debug";
    p1.sanitizer = "asan";
    BuildMatrixPreset p1Copy = p1;
    check(BuildMatrixDashboard::presetSignature(p1) == BuildMatrixDashboard::presetSignature(p1Copy),
          "preset signature deterministic");
    auto cfgArgs = BuildMatrixDashboard::composeConfigureArgs(p1, tmpDir, tmpDir / "build" / "cell1");
    bool hasBuildType = false;
    for (const auto& a : cfgArgs) {
        if (a.find("CMAKE_BUILD_TYPE") != std::string::npos) hasBuildType = true;
    }
    check(hasBuildType, "configure args include build type");

    BuildMatrixRunRequest bmReq;
    bmReq.workspace = tmpDir;
    bmReq.buildRoot = tmpDir / "matrix_build";
    bmReq.parallelJobs = 2;
    bmReq.dryRun = true;
    bmReq.presets = {p1, presets[0]};
    auto bmReport = bm.runMatrix(bmReq, coord, &pulse);
    check(bmReport.cells.size() == 2 && bmReport.skipped == 2 && bmReport.failed == 0 &&
              !bmReport.cells[0].commandLine.empty(),
          "dry-run matrix reports preview commands and skipped cells");
    const auto bmJson = tmpDir / "matrix_report.json";
    check(bm.exportReport(bmJson, bmReport, pres, coord, &pulse, &err),
          "matrix report exported atomically");
    BuildMatrixRunRequest badReq;
    badReq.workspace = tmpDir / "does_not_exist";
    auto badReport = bm.runMatrix(badReq, coord, &pulse);
    check(badReport.cells.empty(), "invalid workspace produces no matrix cells");
    check(coord.activeLeaseCount() == 0, "Build Matrix releases leases");

    // ------------------------------------------------------------------
    // 8. Diagnostic Bundle & Triage
    // ------------------------------------------------------------------
    DiagnosticTriage triage;
    triage.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, DiagnosticTriage::kExtensionId), "Triage registered");

    bool redacted = false;
    const std::string secretText = "Authorization: Bearer abcdefghijklmnopqrstuvwxyz\napi_key=1234567890\n";
    const std::string redactedText = DiagnosticTriage::redactForBundle(secretText, &redacted);
    check(redacted && redactedText.find("[REDACTED]") != std::string::npos &&
              redactedText.find("1234567890") == std::string::npos,
          "triage redacts secret header and key/value pairs");
    auto digest = DiagnosticTriage::summarizePulse(&pulse);
    check(digest.total > 0 && !digest.lines.empty(),
          "Pulse digest summarizes routed extension issues");

    TriageOptions triOpts;
    triOpts.includeToolVersions = false;
    triOpts.includeSessionLogTail = true;
    triOpts.includePulseIssues = true;
    triOpts.includeCrashReports = false;
    triOpts.sessionTailLines = 50;
    const auto bundleDir = tmpDir / "triage_bundle";
    auto bundle = triage.collectBundle(bundleDir, tmpDir, &pulse, triOpts, pres, coord);
    check(bundle.ok && bundle.files.size() >= 4 && !bundle.manifestJson.empty(),
          "triage bundle collected with manifest, env, pulse digest, session tail");
    check(std::filesystem::is_regular_file(bundleDir / "environment.md") &&
              std::filesystem::is_regular_file(bundleDir / "manifest.json"),
          "triage bundle files written on disk");
    check(coord.activeLeaseCount() == 0, "Triage releases leases");

    // ------------------------------------------------------------------
    // Registration, Resolve plan and Pulse routing for all 8 extensions
    // ------------------------------------------------------------------
    auto plan = foundry.analyzeConflicts(inv);
    check(plan.valid, "Resolve produces conflict-free plan with all Batch 7 extensions");
    check(hasEnabledManifest(foundry, StaticAnalysisStudio::kExtensionId) &&
              hasEnabledManifest(foundry, CoverageStudio::kExtensionId) &&
              hasEnabledManifest(foundry, AbiGuard::kExtensionId) &&
              hasEnabledManifest(foundry, PreprocessorExplorer::kExtensionId) &&
              hasEnabledManifest(foundry, FuzzLab::kExtensionId) &&
              hasEnabledManifest(foundry, MergeResolver::kExtensionId) &&
              hasEnabledManifest(foundry, BuildMatrixDashboard::kExtensionId) &&
              hasEnabledManifest(foundry, DiagnosticTriage::kExtensionId),
          "all 8 Batch 7 manifests remain enabled in Foundry");
    check(pulse.sessionLogEntryCount() >= 8, "Pulse session log received lifecycle events");
    check(coord.activeLeaseCount() == 0, "no leases leaked after full Batch 7 suite");

    std::filesystem::remove_all(tmpDir, ec);
    std::cout << "[batch7_extensions_tests] " << (gChecks - gFailures) << "/" << gChecks << " passed\n";
    return gFailures == 0 ? 0 : 1;
}
