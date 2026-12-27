// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace zd::ext {

struct CommandEntry {
    std::string id;
    std::string title;
    std::string category;
    std::function<bool()> handler;
};

struct HookEvent {
    std::string name; // e.g. "onProjectOpen", "onSave", "onBuildComplete"
    std::string payload;
};

using HookHandle = std::uint64_t;

/// Clean C++20 command palette & lifecycle hook registry serving as the host seam
/// for Lua plugins (inspired by luce-editor's plugin composition).
class PluginRegistry {
  public:
    void registerCommand(CommandEntry entry);
    bool unregisterCommand(const std::string& id);
    bool hasCommand(const std::string& id) const;
    bool executeCommand(const std::string& id) const;
    std::vector<CommandEntry> searchCommands(const std::string& query) const;
    std::size_t commandCount() const { return commands_.size(); }

    using HookHandler = std::function<void(const HookEvent&)>;
    HookHandle subscribeHook(const std::string& hookName, HookHandler handler);
    bool unsubscribeHook(const std::string& hookName, HookHandle handle);
    std::size_t emitHook(const HookEvent& event) const;

  private:
    struct HookEntry {
        HookHandle handle = 0;
        HookHandler handler;
    };
    std::unordered_map<std::string, CommandEntry> commands_;
    std::unordered_map<std::string, std::vector<HookEntry>> hooks_;
    HookHandle nextHookHandle_ = 1;
};

} // namespace zd::ext
