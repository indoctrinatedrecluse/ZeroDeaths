// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/task_runner.hpp"

#include "json.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace zd::extensions {

namespace {

using json = nlohmann::json;

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

void emitPulse(zd::events::EventHub* pulse,
               zd::events::EventSeverity sev,
               const std::string& code,
               const std::string& title,
               const std::string& msg) {
    if (!pulse) return;
    zd::events::PulseEvent ev;
    ev.source = "ext.tasks";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = sev;
    ev.code = code;
    ev.title = title;
    ev.message = msg;
    ev.actions = {"inspect_extensions"};
    pulse->publish(std::move(ev));
}

} // namespace

void TaskRunner::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Tasks Runner & Build Profiles";
    m.version = "1.0.0";
    m.kind = ExtensionKind::ToolIntegration;
    m.capabilities = {"process.launch:custom", "storage.tasks.read", "storage.tasks.write"};
    m.requiresExtensions = {{"zd.build.cmake", "", true, false}};
    m.provides = {"tasks.runner"};
    m.ownsTargets = {"task_provider"};
    m.priority = 64;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    seedBuiltins();
    emitPulse(pulse, zd::events::EventSeverity::Info, "TASKS_READY",
              "Tasks Runner loaded (" + std::to_string(tasks_.size()) + " task(s))",
              "Registered zd.tasks.runner with Foundry, Resolve, and Pulse.");
}

void TaskRunner::seedBuiltins() {
    tasks_ = {
        {"task.git_status", "Git: Status (Short)", "git", {"status", "-sb"}, "", "shell", false, true},
        {"task.git_log", "Git: Recent Commits", "git", {"log", "-n", "15", "--oneline", "--decorate"}, "", "shell", false, true},
        {"task.cmake_ver", "CMake: Version Info", "cmake", {"--version"}, "", "build", false, true},
        {"task.ninja_ver", "Ninja: Version Info", "ninja", {"--version"}, "", "build", false, true},
        {"task.cargo_check_ai", "Rust: Check zd-ai", "cargo", {"check", "--manifest-path", "sidecar/zd-ai/Cargo.toml"}, "", "build", false, true},
        {"task.cargo_check_resolve", "Rust: Check zd-resolve", "cargo", {"check", "--manifest-path", "sidecar/zd-resolve/Cargo.toml"}, "", "build", false, true},
    };
}

std::vector<TaskEntry> TaskRunner::filter(const std::string& query) const {
    if (query.empty()) return tasks_;
    const std::string q = toLower(query);
    std::vector<TaskEntry> out;
    for (const auto& t : tasks_) {
        const std::string hay = toLower(t.label + " " + t.command + " " + t.kind);
        if (hay.find(q) != std::string::npos) out.push_back(t);
    }
    return out;
}

bool TaskRunner::upsertTask(TaskEntry entry,
                            zd::resolver::OperationCoordinator& coordinator,
                            zd::events::EventHub& pulse,
                            std::string* errorOut) {
    if (entry.label.empty() || entry.command.empty()) {
        if (errorOut) *errorOut = "Task label and command are required";
        return false;
    }
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        const std::string err = "Task store is currently leased by another operation";
        if (errorOut) *errorOut = err;
        emitPulse(&pulse, zd::events::EventSeverity::Warning, "TASKS_LEASE_BUSY", err, err);
        return false;
    }
    if (entry.id.empty()) {
        entry.id = "user.task." + std::to_string(tasks_.size() + 1);
    }
    entry.builtin = false;

    bool replaced = false;
    for (auto& existing : tasks_) {
        if (existing.id == entry.id) {
            existing = entry;
            replaced = true;
            break;
        }
    }
    if (!replaced) tasks_.push_back(entry);
    coordinator.release(lease);

    emitPulse(&pulse, zd::events::EventSeverity::Success,
              replaced ? "TASK_UPDATED" : "TASK_CREATED",
              std::string(replaced ? "Updated task: " : "Created task: ") + entry.label,
              entry.command);
    return true;
}

bool TaskRunner::removeTask(const std::string& id,
                            zd::resolver::OperationCoordinator& coordinator,
                            zd::events::EventHub& pulse,
                            std::string* errorOut) {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Task store leased";
        return false;
    }
    auto it = std::find_if(tasks_.begin(), tasks_.end(),
                           [&](const TaskEntry& t) { return t.id == id; });
    if (it == tasks_.end()) {
        coordinator.release(lease);
        if (errorOut) *errorOut = "Task not found: " + id;
        return false;
    }
    const std::string label = it->label;
    tasks_.erase(it);
    coordinator.release(lease);
    emitPulse(&pulse, zd::events::EventSeverity::Info, "TASK_REMOVED",
              "Removed task: " + label, id);
    return true;
}

std::string TaskRunner::toJson(const std::vector<TaskEntry>& items) {
    json arr = json::array();
    for (const auto& t : items) {
        if (t.builtin) continue;
        arr.push_back({
            {"id", t.id},
            {"label", t.label},
            {"command", t.command},
            {"args", t.args},
            {"workingDir", t.workingDir},
            {"kind", t.kind},
            {"autoTui", t.autoTui},
        });
    }
    return json({{"version", 1}, {"tasks", arr}}).dump(2);
}

bool TaskRunner::fromJson(const std::string& jsonText, std::vector<TaskEntry>& out) {
    json doc = json::parse(jsonText, nullptr, false);
    if (doc.is_discarded() || !doc.is_object() || !doc.contains("tasks") || !doc["tasks"].is_array()) {
        return false;
    }
    out.clear();
    auto jstr = [](const json& j, const char* k, const std::string& d = {}) {
        return (j.contains(k) && j[k].is_string()) ? j[k].get<std::string>() : d;
    };
    try {
        for (const auto& item : doc["tasks"]) {
            if (!item.is_object()) continue;
            TaskEntry t;
            t.id = jstr(item, "id");
            t.label = jstr(item, "label");
            t.command = jstr(item, "command");
            t.workingDir = jstr(item, "workingDir");
            t.kind = jstr(item, "kind", "shell");
            t.autoTui = (item.contains("autoTui") && item["autoTui"].is_boolean())
                            ? item["autoTui"].get<bool>() : false;
            t.builtin = false;
            if (item.contains("args") && item["args"].is_array()) {
                for (const auto& a : item["args"]) {
                    if (a.is_string()) t.args.push_back(a.get<std::string>());
                }
            }
            if (!t.label.empty() && !t.command.empty()) out.push_back(std::move(t));
        }
    } catch (...) {
        return false;
    }
    return true;
}

bool TaskRunner::loadFromFile(const std::filesystem::path& filePath, zd::events::EventHub* pulse) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    std::vector<TaskEntry> loaded;
    if (!fromJson(ss.str(), loaded)) {
        emitPulse(pulse, zd::events::EventSeverity::Warning, "TASKS_LOAD_FAILED",
                  "Failed to parse tasks.json", filePath.string());
        return false;
    }
    for (auto& t : loaded) {
        auto it = std::find_if(tasks_.begin(), tasks_.end(),
                               [&](const TaskEntry& e) { return e.id == t.id; });
        if (it != tasks_.end()) *it = std::move(t);
        else tasks_.push_back(std::move(t));
    }
    emitPulse(pulse, zd::events::EventSeverity::Info, "TASKS_LOADED",
              "Loaded " + std::to_string(loaded.size()) + " user task(s)", filePath.string());
    return true;
}

bool TaskRunner::saveToFile(const std::filesystem::path& filePath,
                            zd::preservation::PreservationService& preservation,
                            zd::resolver::OperationCoordinator& coordinator,
                            zd::events::EventHub& pulse,
                            std::string* errorOut) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Task store leased";
        return false;
    }
    auto sr = preservation.atomicSave(filePath, toJson(tasks_), "tasks-save");
    coordinator.release(lease);
    if (!sr.ok) {
        if (errorOut) *errorOut = sr.error;
        emitPulse(&pulse, zd::events::EventSeverity::Error, "TASKS_SAVE_FAILED",
                  "Failed to save tasks.json", sr.error);
        return false;
    }
    return true;
}

} // namespace zd::extensions
