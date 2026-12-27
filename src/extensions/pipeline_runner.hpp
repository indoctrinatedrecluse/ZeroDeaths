// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace zd::extensions {

struct PipelineStep {
    std::string label;
    std::string executable;
    std::vector<std::string> args;
    int lastExitCode = 0;
    double lastDurationSec = 0.0;
    bool ran = false;
    bool passed = false;
    std::string lastOutputTail;
};

struct AutomationPipeline {
    std::string id;
    std::string name;
    bool stopOnError = true;
    std::vector<PipelineStep> steps;
};

/// Multi-Step Automation Pipelines (`zd.tasks.pipelines`).
class PipelineRunner {
  public:
    static constexpr const char* kExtensionId = "zd.tasks.pipelines";

    PipelineRunner();

    void registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse = nullptr);

    void seedBuiltins();
    void resetToBuiltins();
    void upsertPipeline(AutomationPipeline p);
    void removePipeline(const std::string& id);
    std::vector<AutomationPipeline>& pipelines() { return pipelines_; }
    const std::vector<AutomationPipeline>& pipelines() const { return pipelines_; }

    /// Runs a pipeline sequentially (call from worker thread). Updates per-step timing & exit code.
    bool runPipeline(const std::string& id,
                     const std::filesystem::path& cwd,
                     zd::resolver::OperationCoordinator& coordinator,
                     std::atomic<bool>* cancelFlag = nullptr,
                     zd::events::EventHub* pulse = nullptr,
                     std::function<int(const PipelineStep&, const std::filesystem::path&, std::string&)> execOverride = {});

    bool saveToFile(const std::filesystem::path& path,
                    zd::preservation::PreservationService& preservation,
                    zd::resolver::OperationCoordinator& coordinator,
                    zd::events::EventHub* pulse = nullptr,
                    std::string* errorOut = nullptr) const;
    bool loadFromFile(const std::filesystem::path& path);

  private:
    std::vector<AutomationPipeline> pipelines_;
};

} // namespace zd::extensions
