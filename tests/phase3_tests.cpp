// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "intel/ast_grep_client.hpp"
#include "intel/scip_index.hpp"
#include "preservation/preservation_service.hpp"
#include "quality/quality_tools.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace fs = std::filesystem;

namespace {

int gFailures = 0;

void check(bool cond, const std::string& label) {
    if (!cond) {
        std::cerr << "[FAIL] " << label << std::endl;
        ++gFailures;
    } else {
        std::cout << "[PASS] " << label << std::endl;
    }
}

void testAstGrepParsingAndAtomicRewrite() {
    const std::string jsonArr = R"JSON([
      {"file": "src/foo.cpp", "text": "rawPtr->run()", "replacement": "safePtr->run()",
       "range": {"start": {"line": 9, "column": 4}, "end": {"line": 9, "column": 17}}}
    ])JSON";
    auto matches = zd::intel::AstGrepClient::parseJsonOutput(jsonArr);
    check(matches.size() == 1, "ast-grep JSON array parsed");
    if (matches.size() == 1) {
        check(matches[0].line == 10 && matches[0].column == 5, "0-based range converted to 1-based");
        check(matches[0].replacement == "safePtr->run()", "replacement text parsed");
    }

    const std::string stream =
        "{\"file\":\"a.cpp\",\"text\":\"foo()\",\"range\":{\"start\":{\"line\":0,\"column\":0}}}\n"
        "{\"file\":\"b.cpp\",\"text\":\"foo()\",\"range\":{\"start\":{\"line\":2,\"column\":1}}}\n";
    check(zd::intel::AstGrepClient::parseJsonOutput(stream).size() == 2,
          "ast-grep JSONL stream parsed");

    const auto dir = fs::temp_directory_path() / "zerodeaths_p3_astgrep";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const auto file = dir / "sample.cpp";
    {
        std::ofstream out(file, std::ios::binary);
        out << "int f() { return legacyCall(); }\n";
    }
    zd::preservation::PreservationService pres(dir / ".history");
    zd::intel::AstMatch m;
    m.file = file.string();
    m.text = "legacyCall()";
    auto saved = zd::intel::AstGrepClient::applyReplacementAtomic(m, "modernCall()", pres);
    check(saved.ok && saved.backupSnapshot.has_value(),
          "ast-grep rewrite creates atomic save + WAL backup");
    {
        std::ifstream in(file, std::ios::binary);
        std::string txt((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        check(txt.find("modernCall()") != std::string::npos, "rewritten file updated");
    }
    fs::remove_all(dir, ec);
}

void testScipIndex() {
    const std::string scipJson = R"({
      "documents": [{
        "relative_path": "src/engine.cpp",
        "symbols": [
          {
            "symbol": "cxx . Engine#tick().",
            "display_name": "Engine::tick",
            "kind": "method",
            "line": 20,
            "relationships": [
              {"symbol": "cxx . Renderer#draw().", "kind": "calls"}
            ]
          },
          {
            "symbol": "cxx . Renderer#draw().",
            "display_name": "Renderer::draw",
            "kind": "method",
            "line": 55
          }
        ],
        "occurrences": [
          {"symbol": "cxx . Engine#tick().", "range": [19, 5], "symbol_roles": 1},
          {"symbol": "cxx . Engine#tick().", "range": [80, 2], "symbol_roles": 0}
        ]
      }]
    })";

    zd::intel::ScipIndex idx;
    std::string err;
    check(idx.loadJson(scipJson, &err), "SCIP JSON loads cleanly");
    check(idx.symbolCount() == 2 && idx.occurrenceCount() == 2, "symbol & occurrence counts match");
    check(idx.definitionsOf("cxx . Engine#tick().").size() == 1, "definition found");
    check(idx.referencesTo("cxx . Engine#tick().").size() == 1, "reference found");
    check(idx.dependentsOf("cxx . Renderer#draw().").size() == 1, "reverse caller dependency found");
    auto summary = idx.toSummaryJson("cxx . Engine#tick().");
    check(summary["referenceCount"] == 1 && summary["dependencies"].size() == 1,
          "SCIP MCP summary JSON populated");
}

void testSanitizersAndBenchmarks() {
    const std::string asanLog =
        "==1234==ERROR: AddressSanitizer: heap-use-after-free on address 0x6020\n"
        "    #0 0x401234 in Engine::tick D:/proj/engine.cpp:42:9\n"
        "src/math.cpp:18:12: runtime error: signed integer overflow\n"
        "WARNING: ThreadSanitizer: data race (pid=5678)\n"
        "    #0 0x501111 in Worker::run /proj/worker.cpp:99\n";
    auto reps = zd::quality::QualityTools::parseSanitizerReports(asanLog);
    check(reps.size() == 3, "parses ASan, UBSan, and TSan reports");
    if (reps.size() == 3) {
        check(reps[0].sanitizer == "ASan" && reps[0].frames.size() == 1 && reps[0].frames[0].line == 42,
              "ASan frame parsed");
        check(reps[1].sanitizer == "UBSan" && reps[1].frames.size() == 1 && reps[1].frames[0].line == 18,
              "UBSan frame parsed");
        check(reps[2].sanitizer == "TSan" && reps[2].frames.size() == 1 && reps[2].frames[0].line == 99,
              "TSan frame parsed");
    }

    const std::string gtestJson = R"({
      "testsuites": [{
        "name": "RopeTest",
        "testsuite": [
          {"name": "InsertWorks", "status": "RUN", "time": "0.004s"},
          {"name": "OverflowFails", "status": "RUN", "time": "0.012s", "failures": [{"failure": "expected 1"}]}
        ]
      }]
    })";
    auto tests = zd::quality::QualityTools::parseGTestJson(gtestJson);
    check(tests.size() == 2 && tests[0].passed && !tests[1].passed,
          "GoogleTest JSON pass/fail parsed");

    const std::string baseJson = R"({"benchmarks":[{"name":"BM_Parse","cpu_time":100.0,"real_time":105.0,"time_unit":"ns","iterations":1000}]})";
    const std::string curJson = R"({"benchmarks":[{"name":"BM_Parse","cpu_time":125.0,"real_time":130.0,"time_unit":"ns","iterations":1000}]})";
    auto base = zd::quality::QualityTools::parseBenchmarkJson(baseJson);
    auto cur = zd::quality::QualityTools::parseBenchmarkJson(curJson);
    auto deltas = zd::quality::QualityTools::compareBenchmarks(base, cur, 5.0);
    check(deltas.size() == 1 && deltas[0].isRegression && std::fabs(deltas[0].percentChange - 25.0) < 0.01,
          "Google Benchmark regression (+25%) detected");

    auto tracyArgs = zd::quality::QualityTools::buildTracyCaptureArgs("out.tracy", 8086, 15);
    check(tracyArgs.size() == 7 && tracyArgs[0] == "-o", "Tracy capture CLI args generated");
}

} // namespace

int main() {
    std::cout << "-> testAstGrepParsingAndAtomicRewrite" << std::endl; testAstGrepParsingAndAtomicRewrite();
    std::cout << "-> testScipIndex" << std::endl; testScipIndex();
    std::cout << "-> testSanitizersAndBenchmarks" << std::endl; testSanitizersAndBenchmarks();

    if (gFailures > 0) {
        std::cerr << "\nPhase 3 tests failed: " << gFailures << std::endl;
        return 1;
    }
    std::cout << "\nAll Phase 3 tests passed." << std::endl;
    return 0;
}
