// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "util/num_parse.hpp"
#include "quality/quality_tools.hpp"

#include "json.hpp"

#include <regex>
#include <sstream>
#include <unordered_map>

namespace zd::quality {

namespace {

using json = nlohmann::json;

double unitScaleToNs(const std::string& unit) {
    if (unit == "ns") return 1.0;
    if (unit == "us") return 1000.0;
    if (unit == "ms") return 1e6;
    if (unit == "s") return 1e9;
    return 1.0;
}

} // namespace

std::vector<SanitizerReport> QualityTools::parseSanitizerReports(const std::string& output) {
    static const std::regex headerRe(
        R"(ERROR:\s*(AddressSanitizer|MemorySanitizer|LeakSanitizer):\s*(.+)$)");
    static const std::regex tsanRe(R"(WARNING:\s*ThreadSanitizer:\s*(.+)$)");
    static const std::regex ubsanRe(
        R"(^(.+?):(\d+):(\d+):\s*runtime error:\s*(.+)$)");
    static const std::regex frameRe(
        R"(^\s*#(\d+)\s+0x[0-9a-fA-F]+\s+in\s+(.+?)\s+([A-Za-z]:[\\/][^:]+|[^:\s]+):(\d+)(?::(\d+))?)");

    std::vector<SanitizerReport> reports;
    SanitizerReport* current = nullptr;

    std::istringstream iss(output);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::smatch m;

        if (std::regex_search(line, m, headerRe)) {
            SanitizerReport r;
            const std::string kind = m[1].str();
            r.sanitizer = (kind == "AddressSanitizer" || kind == "LeakSanitizer") ? "ASan" : "MSan";
            r.summary = m[2].str();
            reports.push_back(std::move(r));
            current = &reports.back();
            continue;
        }
        if (std::regex_search(line, m, tsanRe)) {
            SanitizerReport r;
            r.sanitizer = "TSan";
            r.summary = m[1].str();
            reports.push_back(std::move(r));
            current = &reports.back();
            continue;
        }
        if (std::regex_match(line, m, ubsanRe)) {
            SanitizerReport r;
            r.sanitizer = "UBSan";
            r.summary = m[4].str();
            SanitizerFrame f;
            f.index = 0;
            f.file = m[1].str();
            f.line = zd::util::parseIntOr(m[2].str(), 0);
            f.column = zd::util::parseIntOr(m[3].str(), 0);
            r.frames.push_back(std::move(f));
            reports.push_back(std::move(r));
            current = &reports.back();
            continue;
        }
        if (current && std::regex_search(line, m, frameRe)) {
            SanitizerFrame f;
            f.index = zd::util::parseIntOr(m[1].str(), 0);
            f.function = m[2].str();
            f.file = m[3].str();
            f.line = zd::util::parseIntOr(m[4].str(), 0);
            f.column = m[5].matched ? zd::util::parseIntOr(m[5].str(), 0) : 0;
            current->frames.push_back(std::move(f));
        }
    }
    return reports;
}

std::vector<TestCaseResult> QualityTools::parseGTestJson(const std::string& jsonText) {
    std::vector<TestCaseResult> out;
    json doc;
    try {
        doc = json::parse(jsonText);
    } catch (...) {
        return out;
    }
    if (!doc.contains("testsuites") || !doc["testsuites"].is_array()) {
        return out;
    }
    try {
        for (const auto& suite : doc["testsuites"]) {
            if (!suite.is_object()) continue;
            const std::string suiteName =
                (suite.contains("name") && suite["name"].is_string())
                    ? suite["name"].get<std::string>() : std::string{};
            if (!suite.contains("testsuite") || !suite["testsuite"].is_array()) continue;
            for (const auto& tc : suite["testsuite"]) {
                if (!tc.is_object()) continue;
                TestCaseResult r;
                r.suite = suiteName;
                r.name = (tc.contains("name") && tc["name"].is_string())
                             ? tc["name"].get<std::string>() : std::string{};
                const std::string status = (tc.contains("status") && tc["status"].is_string())
                                               ? tc["status"].get<std::string>() : std::string{};
                r.passed = (status == "RUN") &&
                           (!tc.contains("failures") || (tc["failures"].is_array() && tc["failures"].empty()));
                const std::string timeStr = (tc.contains("time") && tc["time"].is_string())
                                                ? tc["time"].get<std::string>() : std::string{"0s"};
                r.timeSeconds = std::max(0.0, zd::util::parseDoubleOr(timeStr, 0.0));
                if (tc.contains("failures") && tc["failures"].is_array() && !tc["failures"].empty() &&
                    tc["failures"][0].is_object() && tc["failures"][0].contains("failure") &&
                    tc["failures"][0]["failure"].is_string()) {
                    r.failureMessage = tc["failures"][0]["failure"].get<std::string>();
                }
                out.push_back(std::move(r));
            }
        }
    } catch (...) {
        // Skip malformed entries; keep parsed prefix
    }
    return out;
}

std::vector<BenchmarkResult> QualityTools::parseBenchmarkJson(const std::string& jsonText) {
    std::vector<BenchmarkResult> out;
    json doc;
    try {
        doc = json::parse(jsonText);
    } catch (...) {
        return out;
    }
    if (!doc.contains("benchmarks") || !doc["benchmarks"].is_array()) {
        return out;
    }
    try {
        for (const auto& b : doc["benchmarks"]) {
            if (!b.is_object()) continue;
            BenchmarkResult r;
            r.name = (b.contains("name") && b["name"].is_string())
                         ? b["name"].get<std::string>() : std::string{};
            const std::string unit = (b.contains("time_unit") && b["time_unit"].is_string())
                                         ? b["time_unit"].get<std::string>() : std::string{"ns"};
            const double scale = unitScaleToNs(unit);
            const double cpu = (b.contains("cpu_time") && b["cpu_time"].is_number())
                                   ? b["cpu_time"].get<double>() : 0.0;
            const double real = (b.contains("real_time") && b["real_time"].is_number())
                                    ? b["real_time"].get<double>() : 0.0;
            r.cpuTimeNs = cpu * scale;
            r.realTimeNs = real * scale;
            r.iterations = (b.contains("iterations") && b["iterations"].is_number_unsigned())
                               ? b["iterations"].get<std::uint64_t>()
                               : ((b.contains("iterations") && b["iterations"].is_number_integer() &&
                                   b["iterations"].get<std::int64_t>() >= 0)
                                      ? static_cast<std::uint64_t>(b["iterations"].get<std::int64_t>())
                                      : 0ull);
            out.push_back(std::move(r));
        }
    } catch (...) {
        // Skip malformed entries; keep parsed prefix
    }
    return out;
}

std::vector<BenchmarkDelta> QualityTools::compareBenchmarks(
    const std::vector<BenchmarkResult>& baseline,
    const std::vector<BenchmarkResult>& current,
    double regressionThresholdPercent) {
    std::unordered_map<std::string, double> baseMap;
    for (const auto& b : baseline) {
        baseMap[b.name] = b.cpuTimeNs;
    }

    std::vector<BenchmarkDelta> deltas;
    for (const auto& c : current) {
        auto it = baseMap.find(c.name);
        if (it == baseMap.end() || it->second <= 0.0) {
            continue;
        }
        BenchmarkDelta d;
        d.name = c.name;
        d.baselineNs = it->second;
        d.currentNs = c.cpuTimeNs;
        d.percentChange = ((c.cpuTimeNs - it->second) / it->second) * 100.0;
        d.isRegression = d.percentChange >= regressionThresholdPercent;
        deltas.push_back(std::move(d));
    }
    return deltas;
}

std::vector<TestCaseResult> QualityTools::parseCtestOutput(const std::string& output) {
    // Matches: "1/9 Test #1: zerodeaths_phase1_tests ..........   Passed    0.32 sec"
    // or:      "2/9 Test #2: failing_test .....................***Failed    0.10 sec"
    static const std::regex kLine(
        R"(^\s*\d+/\d+\s+Test\s+#\d+:\s+(\S+)\s+\.+\s*(\*{0,3}[A-Za-z ]+?)\s+([0-9]+(?:\.[0-9]+)?)\s*sec\s*$)");
    std::vector<TestCaseResult> out;
    std::istringstream iss(output);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::smatch m;
        if (std::regex_match(line, m, kLine)) {
            TestCaseResult r;
            r.suite = "CTest";
            r.name = m[1].str();
            const std::string status = m[2].str();
            r.passed = (status.find("Passed") != std::string::npos);
            r.timeSeconds = std::atof(m[3].str().c_str());
            if (!r.passed) r.failureMessage = status;
            out.push_back(std::move(r));
        }
    }
    return out;
}

std::vector<std::string> QualityTools::buildTracyCaptureArgs(const std::filesystem::path& outputFile,
                                                             int port,
                                                             int seconds) {
    std::vector<std::string> args = {"-o", outputFile.string(), "-p", std::to_string(port), "-f"};
    if (seconds > 0) {
        args.push_back("-s");
        args.push_back(std::to_string(seconds));
    }
    return args;
}

} // namespace zd::quality
