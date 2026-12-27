// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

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

bool PluginRegistry::unregisterCommand(const std::string& id) {
    return commands_.erase(id) > 0;
}

bool PluginRegistry::hasCommand(const std::string& id) const {
    return commands_.find(id) != commands_.end();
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

HookHandle PluginRegistry::subscribeHook(const std::string& hookName, HookHandler handler) {
    if (hookName.empty() || !handler) {
        return 0;
    }
    const HookHandle handle = nextHookHandle_++;
    hooks_[hookName].push_back({handle, std::move(handler)});
    return handle;
}

bool PluginRegistry::unsubscribeHook(const std::string& hookName, HookHandle handle) {
    if (handle == 0) {
        return false;
    }
    auto it = hooks_.find(hookName);
    if (it == hooks_.end()) {
        return false;
    }
    auto& list = it->second;
    const auto oldSize = list.size();
    list.erase(std::remove_if(list.begin(), list.end(),
                              [handle](const HookEntry& e) { return e.handle == handle; }),
               list.end());
    const bool removed = list.size() != oldSize;
    if (list.empty()) {
        hooks_.erase(it);
    }
    return removed;
}

std::size_t PluginRegistry::emitHook(const HookEvent& event) const {
    auto it = hooks_.find(event.name);
    if (it == hooks_.end()) {
        return 0;
    }
    // Copy so a handler may safely subscribe/unsubscribe while the hook is firing.
    const auto handlers = it->second;
    std::size_t delivered = 0;
    for (const auto& entry : handlers) {
        if (entry.handler) {
            entry.handler(event);
            ++delivered;
        }
    }
    return delivered;
}

} // namespace zd::ext
