// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/keybind_manager.hpp"

#include "json.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <sstream>

namespace zd::extensions {

namespace {

using json = nlohmann::json;

std::string normChord(std::string s) {
    s.erase(std::remove_if(s.begin(), s.end(), [](unsigned char c) { return std::isspace(c); }), s.end());
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

void emitPulse(zd::events::EventHub* pulse,
               zd::events::EventSeverity sev,
               const std::string& code,
               const std::string& title) {
    if (!pulse) return;
    zd::events::PulseEvent ev;
    ev.source = "ext.keybinds";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = sev;
    ev.code = code;
    ev.title = title;
    ev.message = title;
    ev.actions = {"inspect_extensions"};
    pulse->publish(std::move(ev));
}

} // namespace

void KeybindManager::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Keybind & Shortcut Remapper";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"ui.keybinds.read", "ui.keybinds.write", "diagnostics.publish"};
    m.provides = {"ui.keybinds"};
    m.ownsTargets = {"keymap_provider"};
    m.priority = 55;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    seedDefaults();
    emitPulse(pulse, zd::events::EventSeverity::Info, "KEYBINDS_READY",
              "Keybind Remapper loaded (" + std::to_string(bindings_.size()) + " binding(s))");
}

void KeybindManager::seedDefaults() {
    bindings_ = {
        {"zd.palette.all", "Unified Palette (Files / All)", "Ctrl+P", "General"},
        {"zd.palette", "Unified Palette (Commands >)", "Ctrl+Shift+P", "General"},
        {"zd.docs.open", "Open Searchable Documentation", "F1", "General"},
        {"zd.ext.keybinds", "Open Keyboard Shortcuts", "Ctrl+Shift+K", "General"},
        {"zd.file.save", "Save / Format Active File", "Ctrl+S", "General"},
        {"zd.modal.close", "Close Active Palette / Modal", "Esc", "General"},
        {"zd.terminal.toggle", "Toggle Terminal / TUI Drawer", "Ctrl+`", "View"},
        {"zd.search", "Workspace Search & Replace", "Ctrl+Shift+F", "View"},
        {"zd.vcs.studio", "Open Git Studio", "Ctrl+Shift+G", "VCS"},
        {"zd.cpp.switch_hs", "Switch Header / Source", "Alt+O", "C++"},
        {"zd.cpp.run_single", "Run Active Single File", "Ctrl+Shift+R", "C++"},
        {"zd.build.run", "Build Project", "Ctrl+Shift+B", "Build"},
        {"zd.run.no_debug", "Run Target Without Debugger", "Ctrl+F5", "Build"},
        {"zd.debug.start", "Start / Continue Debugging", "F5", "Debug"},
        {"zd.debug.stop", "Stop Debugging", "Shift+F5", "Debug"},
        {"zd.debug.toggle_bp", "Toggle Breakpoint at Caret", "F9", "Debug"},
        {"zd.debug.step_over", "Step Over", "F10", "Debug"},
        {"zd.debug.step_into", "Step Into", "F11", "Debug"},
        {"zd.debug.step_out", "Step Out", "Shift+F11", "Debug"},
        {"zd.ext.snippets", "Open Snippet Manager", "Ctrl+Shift+S", "Extensions"},
        {"zd.ext.tasks", "Open Tasks Runner", "Ctrl+Shift+T", "Extensions"},
        {"zd.ext.bookmarks", "Open Bookmarks", "Ctrl+Shift+M", "Extensions"},
        {"zd.ext.layouts", "Open Session & Layout Presets", "Ctrl+Shift+L", "Extensions"},
        {"zd.ext.health", "Open Project Health Dashboard", "Ctrl+Shift+H", "Extensions"},
        {"zd.ext.themes", "Open Theme & Accent Studio", "", "Extensions"},
        {"zd.ext.todos", "Open TODO / FIXME Explorer", "", "Extensions"},
        {"zd.ext.clipboard", "Open Clipboard Ring", "", "Extensions"},
    };
}

std::string KeybindManager::exportMarkdown() const {
    std::ostringstream oss;
    oss << "# Zero Deaths Keyboard Shortcuts\n\n";
    oss << "| Category | Command | Shortcut |\n| --- | --- | --- |\n";
    for (const auto& b : bindings_) {
        oss << "| " << b.category << " | " << b.label << " | "
            << (b.chord.empty() ? "*(unbound)*" : ("`" + b.chord + "`")) << " |\n";
    }
    return oss.str();
}

std::string KeybindManager::chordFor(const std::string& commandId) const {
    for (const auto& b : bindings_) {
        if (b.commandId == commandId) return b.chord;
    }
    return {};
}

std::vector<KeybindConflict> KeybindManager::detectConflicts() const {
    std::map<std::string, std::vector<std::string>> byChord;
    for (const auto& b : bindings_) {
        const std::string k = normChord(b.chord);
        if (k.empty()) continue;
        byChord[k].push_back(b.commandId);
    }
    std::vector<KeybindConflict> out;
    for (const auto& [chord, ids] : byChord) {
        if (ids.size() > 1) {
            out.push_back({chord, ids});
        }
    }
    return out;
}

bool KeybindManager::setChord(const std::string& commandId,
                              const std::string& newChord,
                              zd::resolver::OperationCoordinator& coordinator,
                              zd::events::EventHub& pulse,
                              std::string* errorOut) {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Keymap store is currently leased";
        return false;
    }
    auto it = std::find_if(bindings_.begin(), bindings_.end(),
                           [&](const KeybindEntry& b) { return b.commandId == commandId; });
    if (it == bindings_.end()) {
        coordinator.release(lease);
        if (errorOut) *errorOut = "Unknown command: " + commandId;
        return false;
    }
    it->chord = newChord;
    coordinator.release(lease);

    const auto conflicts = detectConflicts();
    if (!conflicts.empty()) {
        emitPulse(&pulse, zd::events::EventSeverity::Warning, "KEYBIND_CONFLICT",
                  "Shortcut conflict detected on '" + newChord + "' (" +
                      std::to_string(conflicts.size()) + " collision(s))");
    } else {
        emitPulse(&pulse, zd::events::EventSeverity::Success, "KEYBIND_UPDATED",
                  "Updated shortcut for " + it->label + " -> " + newChord);
    }
    return true;
}

void KeybindManager::resetDefaults(zd::resolver::OperationCoordinator& coordinator,
                                   zd::events::EventHub& pulse) {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) return;
    seedDefaults();
    coordinator.release(lease);
    emitPulse(&pulse, zd::events::EventSeverity::Info, "KEYBINDS_RESET",
              "Reset keybinds to defaults");
}

std::string KeybindManager::toJson(const std::vector<KeybindEntry>& items) {
    json mapObj = json::object();
    for (const auto& b : items) {
        mapObj[b.commandId] = b.chord;
    }
    return json({{"version", 1}, {"bindings", mapObj}}).dump(2);
}

bool KeybindManager::fromJson(const std::string& jsonText, std::vector<KeybindEntry>& out) {
    json doc = json::parse(jsonText, nullptr, false);
    if (doc.is_discarded() || !doc.is_object() || !doc.contains("bindings") || !doc["bindings"].is_object()) {
        return false;
    }
    for (auto it = doc["bindings"].begin(); it != doc["bindings"].end(); ++it) {
        if (!it.value().is_string()) continue;
        const std::string cmd = it.key();
        const std::string chord = it.value().get<std::string>();
        auto f = std::find_if(out.begin(), out.end(),
                              [&](const KeybindEntry& b) { return b.commandId == cmd; });
        if (f != out.end()) f->chord = chord;
    }
    return true;
}

bool KeybindManager::loadFromFile(const std::filesystem::path& filePath, zd::events::EventHub* pulse) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    if (!fromJson(ss.str(), bindings_)) {
        emitPulse(pulse, zd::events::EventSeverity::Warning, "KEYBINDS_LOAD_FAILED",
                  "Failed to parse keybinds.json");
        return false;
    }
    emitPulse(pulse, zd::events::EventSeverity::Info, "KEYBINDS_LOADED",
              "Loaded custom keybinds");
    return true;
}

bool KeybindManager::saveToFile(const std::filesystem::path& filePath,
                                zd::preservation::PreservationService& preservation,
                                zd::resolver::OperationCoordinator& coordinator,
                                zd::events::EventHub& pulse,
                                std::string* errorOut) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Keymap store leased";
        return false;
    }
    auto sr = preservation.atomicSave(filePath, toJson(bindings_), "keybinds-save");
    coordinator.release(lease);
    if (!sr.ok) {
        if (errorOut) *errorOut = sr.error;
        emitPulse(&pulse, zd::events::EventSeverity::Error, "KEYBINDS_SAVE_FAILED",
                  "Failed to save keybinds.json");
        return false;
    }
    return true;
}

} // namespace zd::extensions
