// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/pipeline_runner.hpp"

#include "extensions/cli_exec.hpp"
#include "json.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <sstream>

namespace zd::extensions {

namespace {

using json = nlohmann::json;

void emitPipelineEvent(zd::events::EventHub* pulse,
                       zd::events::EventSeverity sev,
                       const std::string& code,
                       const std::string& title,
                       const std::string& msg,
                       const std::string& dedupKey = {}) {
    if (!pulse) return;
    zd::events::PulseEvent ev;
    ev.source = "ext.pipelines";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = sev;
    ev.code = code;
    ev.title = title;
    ev.message = msg;
    ev.dedupKey = dedupKey;
    ev.actions = {"inspect_extensions"};
    pulse->publish(std::move(ev));
}

std::string tailString(const std::string& s, std::size_t maxChars = 1200) {
    if (s.size() <= maxChars) return s;
    return "...\n" + s.substr(s.size() - maxChars);
}

} // namespace

PipelineRunner::PipelineRunner() {
    seedBuiltins();
}

void PipelineRunner::registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Multi-Step Automation Pipelines";
    m.version = "1.0.0";
    m.kind = ExtensionKind::ToolIntegration;
    m.capabilities = {"process.launch", "workspace.read", "workspace.write"};
    m.requiresExtensions = {
        {"zd.tasks.runner", "", true, true},
    };
    m.provides = {"tasks.pipelines"};
    m.ownsTargets = {"pipelines_panel"};
    m.priority = 55;
    m.state = LifecycleState::Enabled;
    extMgr.upsertManifest(std::move(m));

    emitPipelineEvent(pulse,
                      zd::events::EventSeverity::Info,
                      "PIPELINES_READY",
                      "Automation Pipelines loaded",
                      std::to_string(pipelines_.size()) + " pipeline(s) ready for sequential execution.",
                      "ext.pipelines.ready");
}

void PipelineRunner::seedBuiltins() {
    if (!pipelines_.empty()) return;

    AutomationPipeline rel;
    rel.id = "builtin-release-verify";
    rel.name = "Full Release Verify";
    rel.stopOnError = true;
    rel.steps = {
        {"Configure (win-x64-release)", "cmake", {"--preset", "win-x64-release"}},
        {"Build Release", "cmake", {"--build", "--preset", "win-x64-release"}},
        {"Run CTest", "ctest", {"--test-dir", "build/win-x64-release", "--output-on-failure"}},
    };
    pipelines_.push_back(std::move(rel));

    AutomationPipeline san;
    san.id = "builtin-sanitizer-check";
    san.name = "Sanitizer Build + Test";
    san.stopOnError = true;
    san.steps = {
        {"Configure Debug", "cmake", {"--preset", "win-x64-debug"}},
        {"Build Debug", "cmake", {"--build", "--preset", "win-x64-debug"}},
        {"Run CTest", "ctest", {"--test-dir", "build/win-x64-debug", "--output-on-failure"}},
    };
    pipelines_.push_back(std::move(san));

    AutomationPipeline lint;
    lint.id = "builtin-format-lint";
    lint.name = "Format + Status Check";
    lint.stopOnError = false;
    lint.steps = {
        {"Git Status", "git", {"status", "--short"}},
        {"CMake Version", "cmake", {"--version"}},
    };
    pipelines_.push_back(std::move(lint));
}

void PipelineRunner::resetToBuiltins() {
    pipelines_.clear();
    seedBuiltins();
}

void PipelineRunner::upsertPipeline(AutomationPipeline p) {
    if (p.id.empty()) return;
    for (auto& existing : pipelines_) {
        if (existing.id == p.id) {
            existing = std::move(p);
            return;
        }
    }
    pipelines_.push_back(std::move(p));
}

void PipelineRunner::removePipeline(const std::string& id) {
    pipelines_.erase(std::remove_if(pipelines_.begin(), pipelines_.end(),
                                    [&](const AutomationPipeline& p) { return p.id == id; }),
                     pipelines_.end());
}

bool PipelineRunner::runPipeline(
    const std::string& id,
    const std::filesystem::path& cwd,
    zd::resolver::OperationCoordinator& coordinator,
    std::atomic<bool>* cancelFlag,
    zd::events::EventHub* pulse,
    std::function<int(const PipelineStep&, const std::filesystem::path&, std::string&)> execOverride) {
    AutomationPipeline* target = nullptr;
    for (auto& p : pipelines_) {
        if (p.id == id) {
            target = &p;
            break;
        }
    }
    if (!target) {
        emitPipelineEvent(pulse, zd::events::EventSeverity::Error, "PIPELINE_NOT_FOUND",
                          "Pipeline not found", "Unknown pipeline id: " + id);
        return false;
    }

    const auto lease = coordinator.tryAcquire("ext:pipelines:run:" + id, kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        emitPipelineEvent(pulse, zd::events::EventSeverity::Warning, "PIPELINE_LEASE_BUSY",
                          "Pipeline already running", "Pipeline '" + target->name + "' holds an active lease.");
        return false;
    }

    emitPipelineEvent(pulse, zd::events::EventSeverity::Info, "PIPELINE_STARTED",
                      "Pipeline started: " + target->name,
                      std::to_string(target->steps.size()) + " step(s) queued.");

    for (auto& s : target->steps) {
        s.ran = false;
        s.passed = false;
        s.lastExitCode = 0;
        s.lastDurationSec = 0.0;
        s.lastOutputTail.clear();
    }

    bool allPassed = true;
    for (std::size_t i = 0; i < target->steps.size(); ++i) {
        if (cancelFlag && cancelFlag->load()) {
            allPassed = false;
            emitPipelineEvent(pulse, zd::events::EventSeverity::Warning, "PIPELINE_CANCELLED",
                              "Pipeline cancelled: " + target->name,
                              "Stopped before step " + std::to_string(i + 1) + ".");
            break;
        }
        auto& step = target->steps[i];
        const auto t0 = std::chrono::steady_clock::now();
        std::string combinedOutput;
        int rc = 1;
        if (execOverride) {
            rc = execOverride(step, cwd, combinedOutput);
        } else {
            const auto out = detail::runCliQuiet(cwd, step.executable, step.args, 120000);
            rc = out.started ? out.exitCode : -1;
            combinedOutput = out.stdoutText;
            if (!out.stderrText.empty()) {
                if (!combinedOutput.empty()) combinedOutput += "\n";
                combinedOutput += out.stderrText;
            }
        }
        const auto t1 = std::chrono::steady_clock::now();

        step.ran = true;
        step.lastExitCode = rc;
        step.passed = (rc == 0);
        step.lastDurationSec = std::chrono::duration<double>(t1 - t0).count();
        step.lastOutputTail = tailString(combinedOutput);

        if (!step.passed) {
            allPassed = false;
            if (target->stopOnError) {
                emitPipelineEvent(pulse, zd::events::EventSeverity::Error, "PIPELINE_STEP_FAILED",
                                  "Pipeline failed at: " + step.label,
                                  "Exit code " + std::to_string(rc) + " (stopOnError enabled).");
                break;
            }
        }
    }

    coordinator.release(lease);

    if (allPassed) {
        emitPipelineEvent(pulse, zd::events::EventSeverity::Success, "PIPELINE_SUCCEEDED",
                          "Pipeline passed: " + target->name,
                          "All " + std::to_string(target->steps.size()) + " step(s) succeeded.");
    } else if (!(cancelFlag && cancelFlag->load())) {
        emitPipelineEvent(pulse, zd::events::EventSeverity::Error, "PIPELINE_FAILED",
                          "Pipeline finished with failures: " + target->name,
                          "Check step outputs inside Automation Pipelines.");
    }
    return allPassed;
}

bool PipelineRunner::saveToFile(const std::filesystem::path& path,
                                zd::preservation::PreservationService& preservation,
                                zd::resolver::OperationCoordinator& coordinator,
                                zd::events::EventHub* pulse,
                                std::string* errorOut) const {
    const auto lease = coordinator.tryAcquire("ext:pipelines:store", kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        const std::string msg = "Could not acquire write lease for pipelines.json.";
        if (errorOut) *errorOut = msg;
        emitPipelineEvent(pulse, zd::events::EventSeverity::Warning, "PIPELINE_SAVE_LEASE_BUSY",
                          "Pipelines save deferred", msg);
        return false;
    }

    json arr = json::array();
    for (const auto& p : pipelines_) {
        json steps = json::array();
        for (const auto& s : p.steps) {
            steps.push_back({
                {"label", s.label},
                {"executable", s.executable},
                {"args", s.args},
            });
        }
        arr.push_back({
            {"id", p.id},
            {"name", p.name},
            {"stopOnError", p.stopOnError},
            {"steps", steps},
        });
    }
    const auto res = preservation.atomicSave(path, arr.dump(2), "pipelines_save");
    coordinator.release(lease);

    if (!res.ok) {
        if (errorOut) *errorOut = res.error;
        emitPipelineEvent(pulse, zd::events::EventSeverity::Error, "PIPELINE_SAVE_FAILED",
                          "Failed to save pipelines", res.error);
        return false;
    }
    return true;
}

bool PipelineRunner::loadFromFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    json doc = json::parse(ss.str(), nullptr, false);
    if (doc.is_discarded() || !doc.is_array()) return false;

    std::vector<AutomationPipeline> loaded;
    for (const auto& item : doc) {
        if (!item.is_object()) continue;
        AutomationPipeline p;
        p.id = item.value("id", std::string{});
        p.name = item.value("name", p.id);
        p.stopOnError = item.value("stopOnError", true);
        if (item.contains("steps") && item["steps"].is_array()) {
            for (const auto& s : item["steps"]) {
                if (!s.is_object()) continue;
                PipelineStep st;
                st.label = s.value("label", std::string{});
                st.executable = s.value("executable", std::string{});
                if (s.contains("args") && s["args"].is_array()) {
                    for (const auto& a : s["args"]) {
                        if (a.is_string()) st.args.push_back(a.get<std::string>());
                    }
                }
                if (!st.executable.empty()) p.steps.push_back(std::move(st));
            }
        }
        if (!p.id.empty()) loaded.push_back(std::move(p));
    }
    if (!loaded.empty()) pipelines_ = std::move(loaded);
    return true;
}

} // namespace zd::extensions
