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

struct TaskEntry {
    std::string id;
    std::string label;
    std::string command;
    std::vector<std::string> args;
    std::string workingDir; // empty => workspace root
    std::string kind = "shell"; // "build", "test", "shell", "tool"
    bool autoTui = false;
    bool builtin = false;
};

/// Tasks Runner & Build Profiles extension (`zd.tasks.runner`).
class TaskRunner {
  public:
    static constexpr const char* kExtensionId = "zd.tasks.runner";
    static constexpr const char* kResourceKey = "tasks.store";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);
    void seedBuiltins();

    const std::vector<TaskEntry>& all() const { return tasks_; }
    std::vector<TaskEntry> filter(const std::string& query) const;

    bool upsertTask(TaskEntry entry,
                    zd::resolver::OperationCoordinator& coordinator,
                    zd::events::EventHub& pulse,
                    std::string* errorOut = nullptr);
    bool removeTask(const std::string& id,
                    zd::resolver::OperationCoordinator& coordinator,
                    zd::events::EventHub& pulse,
                    std::string* errorOut = nullptr);

    bool loadFromFile(const std::filesystem::path& filePath,
                      zd::events::EventHub* pulse = nullptr);
    bool saveToFile(const std::filesystem::path& filePath,
                    zd::preservation::PreservationService& preservation,
                    zd::resolver::OperationCoordinator& coordinator,
                    zd::events::EventHub& pulse,
                    std::string* errorOut = nullptr) const;

    static std::string toJson(const std::vector<TaskEntry>& items);
    static bool fromJson(const std::string& jsonText, std::vector<TaskEntry>& out);

  private:
    std::vector<TaskEntry> tasks_;
};

} // namespace zd::extensions
