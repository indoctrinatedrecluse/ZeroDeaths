// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace zd::extensions {

struct FuzzTarget {
    std::string name;
    std::string path;
    std::string engine;
    std::string corpusDir;
};

struct FuzzRunConfig {
    std::string engine = "libfuzzer"; // libfuzzer | afl | standalone
    std::string targetExe;
    std::string targetBinary; // instrumented target for afl-fuzz (`-- <binary>`)
    std::vector<std::string> extraArgs;
    std::string corpusDir;
    std::string artifactDir;
    int maxTotalTimeSec = 30;
};

struct FuzzCrash {
    std::string hash;
    std::string dedupKey;
    std::string artifactPath;
    std::string signal;
    std::string stackSummary;
};

struct FuzzRunResult {
    bool ok = false;
    bool started = false;
    bool timedOut = false;
    int exitCode = -1;
    std::string engine;
    std::string error;
    std::string output;
    std::vector<FuzzCrash> crashes;
};

struct CorpusStats {
    int files = 0;
    int totalBytes = 0;
    std::vector<std::pair<std::string, std::size_t>> entries;
};

/// LibFuzzer/AFL Harness & Corpus Manager (`zd.cpp.fuzz_lab`).
class FuzzLab {
  public:
    static constexpr const char* kExtensionId = "zd.cpp.fuzz_lab";
    static constexpr const char* kResourceKey = "cpp.fuzz_lab";
    static constexpr const char* kPulseSource = "ext.fuzz_lab";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static std::string generateHarness(const std::string& targetName,
                                       const std::string& functionSignature,
                                       const std::string& engine = "libfuzzer");
    static std::vector<FuzzTarget> discoverTargets(const std::filesystem::path& root);
    static CorpusStats inspectCorpus(const std::filesystem::path& dir);
    static std::vector<FuzzCrash> dedupeCrashTexts(
        const std::vector<std::pair<std::string, std::string>>& artifacts);
    static std::vector<FuzzCrash> collectCrashArtifacts(
        const std::filesystem::path& artifactDir);
    static std::string normalizeCrashText(const std::string& raw);
    static std::string buildRunArgsPreview(const FuzzRunConfig& config);

    bool scaffoldTarget(const std::filesystem::path& root,
                        const std::string& name,
                        const std::string& functionSignature,
                        const std::string& engine,
                        zd::preservation::PreservationService& preservation,
                        zd::resolver::OperationCoordinator& coordinator,
                        zd::events::EventHub* pulse = nullptr,
                        std::string* errorOut = nullptr) const;

    bool importCorpus(const std::filesystem::path& sourceDir,
                      const std::filesystem::path& corpusDir,
                      zd::preservation::PreservationService& preservation,
                      zd::resolver::OperationCoordinator& coordinator,
                      zd::events::EventHub* pulse = nullptr,
                      int* importedOut = nullptr,
                      std::string* errorOut = nullptr) const;

    FuzzRunResult runTarget(const FuzzRunConfig& config,
                            const std::filesystem::path& cwd,
                            unsigned long timeoutMs,
                            zd::resolver::OperationCoordinator& coordinator,
                            zd::events::EventHub* pulse = nullptr) const;

    static void cancelActiveRun(zd::resolver::OperationCoordinator& coordinator,
                                zd::events::EventHub* pulse = nullptr);
};

} // namespace zd::extensions
