// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace zd::quality {

struct SanitizerFrame {
    int index = 0;
    std::string function;
    std::string file;
    int line = 0;
    int column = 0;
};

struct SanitizerReport {
    std::string sanitizer; // "ASan", "UBSan", "TSan", "MSan"
    std::string summary;
    std::vector<SanitizerFrame> frames;
};

struct TestCaseResult {
    std::string suite;
    std::string name;
    bool passed = false;
    double timeSeconds = 0.0;
    std::string failureMessage;
};

struct BenchmarkResult {
    std::string name;
    double cpuTimeNs = 0.0;
    double realTimeNs = 0.0;
    std::uint64_t iterations = 0;
};

struct BenchmarkDelta {
    std::string name;
    double baselineNs = 0.0;
    double currentNs = 0.0;
    double percentChange = 0.0; // >0 = slower (regression), <0 = faster
    bool isRegression = false;
};

/// Phase 3 quality, profiling, and testing utilities:
/// - ASan / UBSan / TSan / MSan report parsing -> clickable frames
/// - Tracy capture launcher command builder (BSD-3-Clause external tool)
/// - GoogleTest JSON & Google Benchmark JSON parsing + regression detection
class QualityTools {
  public:
    static std::vector<SanitizerReport> parseSanitizerReports(const std::string& output);
    static std::vector<TestCaseResult> parseCtestOutput(const std::string& output);
    static std::vector<TestCaseResult> parseGTestJson(const std::string& jsonText);
    static std::vector<BenchmarkResult> parseBenchmarkJson(const std::string& jsonText);
    static std::vector<BenchmarkDelta> compareBenchmarks(
        const std::vector<BenchmarkResult>& baseline,
        const std::vector<BenchmarkResult>& current,
        double regressionThresholdPercent = 5.0);

    static std::vector<std::string> buildTracyCaptureArgs(const std::filesystem::path& outputFile,
                                                          int port = 8086,
                                                          int seconds = 10);
};

} // namespace zd::quality
