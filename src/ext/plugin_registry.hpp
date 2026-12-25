// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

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

/// Clean C++20 command palette & lifecycle hook registry serving as the host seam
/// for future Lua 5.4 plugins (inspired by luce-editor's plugin composition).
class PluginRegistry {
  public:
    void registerCommand(CommandEntry entry);
    bool executeCommand(const std::string& id) const;
    std::vector<CommandEntry> searchCommands(const std::string& query) const;
    std::size_t commandCount() const { return commands_.size(); }

    using HookHandler = std::function<void(const HookEvent&)>;
    void subscribeHook(const std::string& hookName, HookHandler handler);
    std::size_t emitHook(const HookEvent& event) const;

  private:
    std::unordered_map<std::string, CommandEntry> commands_;
    std::unordered_map<std::string, std::vector<HookHandler>> hooks_;
};

} // namespace zd::ext
