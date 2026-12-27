// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

struct BenchSample {
    std::string name;
    std::string kind; // "build" or "benchmark"
    double valueMs = 0.0;
    std::string timestamp;
};

struct BenchDelta {
    std::string name;
    std::string kind;
    double baselineMs = 0.0;
    double latestMs = 0.0;
    double deltaPct = 0.0; // positive = slower (regression)
    bool regressed = false;
    std::vector<double> history;
};

/// Real build-time & Google Benchmark regression tracker (`zd.cpp.perf_diff`).
class BenchTracker {
  public:
    static constexpr const char* kExtensionId = "zd.cpp.perf_diff";
    static constexpr const char* kResourceKey = "cpp.perf_diff";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    void recordSample(const std::string& name,
                      const std::string& kind,
                      double valueMs,
                      zd::events::EventHub* pulse = nullptr);

    /// Imports Google Benchmark `--benchmark_format=json` output.
    std::size_t importGoogleBenchmarkJson(const std::string& jsonText,
                                          zd::events::EventHub* pulse = nullptr);

    std::vector<BenchDelta> computeDeltas(double regressionThresholdPct = 10.0) const;
    const std::vector<BenchSample>& samples() const { return samples_; }
    void clear();

    bool loadFromFile(const std::filesystem::path& filePath, zd::events::EventHub* pulse = nullptr);
    bool saveToFile(const std::filesystem::path& filePath,
                    zd::preservation::PreservationService& preservation,
                    zd::resolver::OperationCoordinator& coordinator,
                    zd::events::EventHub& pulse,
                    std::string* errorOut = nullptr) const;

    static std::string toJson(const std::vector<BenchSample>& items);
    static bool fromJson(const std::string& jsonText, std::vector<BenchSample>& out);

  private:
    std::vector<BenchSample> samples_;
};

} // namespace zd::extensions
