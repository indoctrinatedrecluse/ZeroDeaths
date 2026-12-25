// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#include "ext/plugin_registry.hpp"

#include <algorithm>
#include <cctype>

namespace zd::ext {

namespace {

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

} // namespace

void PluginRegistry::registerCommand(CommandEntry entry) {
    if (entry.id.empty()) {
        return;
    }
    const std::string key = entry.id;
    commands_[key] = std::move(entry);
}

bool PluginRegistry::executeCommand(const std::string& id) const {
    auto it = commands_.find(id);
    if (it == commands_.end() || !it->second.handler) {
        return false;
    }
    return it->second.handler();
}

std::vector<CommandEntry> PluginRegistry::searchCommands(const std::string& query) const {
    const std::string lowQ = toLower(query);
    std::vector<CommandEntry> out;
    for (const auto& [_, cmd] : commands_) {
        if (lowQ.empty() ||
            toLower(cmd.id).find(lowQ) != std::string::npos ||
            toLower(cmd.title).find(lowQ) != std::string::npos ||
            toLower(cmd.category).find(lowQ) != std::string::npos) {
            out.push_back(cmd);
        }
    }
    std::sort(out.begin(), out.end(), [](const CommandEntry& a, const CommandEntry& b) {
        return a.title < b.title;
    });
    return out;
}

void PluginRegistry::subscribeHook(const std::string& hookName, HookHandler handler) {
    if (hookName.empty() || !handler) {
        return;
    }
    hooks_[hookName].push_back(std::move(handler));
}

std::size_t PluginRegistry::emitHook(const HookEvent& event) const {
    auto it = hooks_.find(event.name);
    if (it == hooks_.end()) {
        return 0;
    }
    for (const auto& cb : it->second) {
        cb(event);
    }
    return it->second.size();
}

} // namespace zd::ext
