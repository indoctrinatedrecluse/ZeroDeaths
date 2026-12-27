// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/layout_presets.hpp"

#include "json.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace zd::extensions {

namespace {

using json = nlohmann::json;

void emitPulse(zd::events::EventHub* pulse,
               zd::events::EventSeverity sev,
               const std::string& code,
               const std::string& title) {
    if (!pulse) return;
    zd::events::PulseEvent ev;
    ev.source = "ext.layouts";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = sev;
    ev.code = code;
    ev.title = title;
    ev.message = title;
    ev.actions = {"inspect_extensions"};
    pulse->publish(std::move(ev));
}

} // namespace

void LayoutPresetManager::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Session & Layout Presets";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"ui.layout.write", "storage.layouts.read", "storage.layouts.write"};
    m.provides = {"ui.layouts"};
    m.ownsTargets = {"layout_preset_store"};
    m.priority = 48;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    seedBuiltins();
    emitPulse(pulse, zd::events::EventSeverity::Info, "LAYOUTS_READY",
              "Layout Presets loaded (" + std::to_string(presets_.size()) + ")");
}

void LayoutPresetManager::seedBuiltins() {
    presets_ = {
        {"coding", "Coding", true, false, 310.0f, 215.0f, 0, 0, true},
        {"debugging", "Debugging", true, true, 330.0f, 260.0f, 4, 4, true},
        {"git_review", "Git Review", true, true, 340.0f, 240.0f, 2, 2, true},
        {"minimal", "Minimal Focus", false, false, 310.0f, 215.0f, 0, 0, true},
        {"tui_console", "TUI Console", false, true, 310.0f, 275.0f, 0, 0, true},
    };
}

const LayoutPreset* LayoutPresetManager::find(const std::string& id) const {
    for (const auto& p : presets_) {
        if (p.id == id) return &p;
    }
    return nullptr;
}

bool LayoutPresetManager::upsertPreset(LayoutPreset preset,
                                       zd::resolver::OperationCoordinator& coordinator,
                                       zd::events::EventHub& pulse,
                                       std::string* errorOut) {
    if (preset.name.empty()) {
        if (errorOut) *errorOut = "Layout name is required";
        return false;
    }
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Layout store leased";
        return false;
    }
    if (preset.id.empty()) preset.id = "user.layout." + std::to_string(presets_.size() + 1);
    preset.builtin = false;
    auto it = std::find_if(presets_.begin(), presets_.end(),
                           [&](const LayoutPreset& p) { return p.id == preset.id; });
    if (it != presets_.end()) *it = preset;
    else presets_.push_back(preset);
    coordinator.release(lease);
    emitPulse(&pulse, zd::events::EventSeverity::Success, "LAYOUT_SAVED",
              "Saved layout preset: " + preset.name);
    return true;
}

bool LayoutPresetManager::removePreset(const std::string& id,
                                       zd::resolver::OperationCoordinator& coordinator,
                                       zd::events::EventHub& pulse,
                                       std::string* errorOut) {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Layout store leased";
        return false;
    }
    auto it = std::find_if(presets_.begin(), presets_.end(),
                           [&](const LayoutPreset& p) { return p.id == id && !p.builtin; });
    if (it == presets_.end()) {
        coordinator.release(lease);
        if (errorOut) *errorOut = "User layout not found";
        return false;
    }
    const std::string name = it->name;
    presets_.erase(it);
    coordinator.release(lease);
    emitPulse(&pulse, zd::events::EventSeverity::Info, "LAYOUT_REMOVED",
              "Removed layout preset: " + name);
    return true;
}

std::string LayoutPresetManager::toJson(const std::vector<LayoutPreset>& items) {
    json arr = json::array();
    for (const auto& p : items) {
        if (p.builtin) continue;
        arr.push_back({
            {"id", p.id},
            {"name", p.name},
            {"sidebarOpen", p.sidebarOpen},
            {"bottomOpen", p.bottomOpen},
            {"sidebarWidth", p.sidebarWidth},
            {"bottomHeight", p.bottomHeight},
            {"activeSidebar", p.activeSidebar},
            {"activeBottom", p.activeBottom},
        });
    }
    return json({{"version", 1}, {"layouts", arr}}).dump(2);
}

bool LayoutPresetManager::fromJson(const std::string& jsonText, std::vector<LayoutPreset>& out) {
    json doc = json::parse(jsonText, nullptr, false);
    if (doc.is_discarded() || !doc.is_object() || !doc.contains("layouts") || !doc["layouts"].is_array()) {
        return false;
    }
    out.clear();
    auto jstr = [](const json& j, const char* k) {
        return (j.contains(k) && j[k].is_string()) ? j[k].get<std::string>() : std::string{};
    };
    auto jbool = [](const json& j, const char* k, bool d) {
        return (j.contains(k) && j[k].is_boolean()) ? j[k].get<bool>() : d;
    };
    auto jnum = [](const json& j, const char* k, float d) {
        return (j.contains(k) && j[k].is_number()) ? j[k].get<float>() : d;
    };
    auto jint = [](const json& j, const char* k, int d) {
        return (j.contains(k) && j[k].is_number_integer()) ? j[k].get<int>() : d;
    };
    try {
        for (const auto& item : doc["layouts"]) {
            if (!item.is_object()) continue;
            LayoutPreset p;
            p.id = jstr(item, "id");
            p.name = jstr(item, "name");
            p.sidebarOpen = jbool(item, "sidebarOpen", true);
            p.bottomOpen = jbool(item, "bottomOpen", false);
            p.sidebarWidth = jnum(item, "sidebarWidth", 310.0f);
            p.bottomHeight = jnum(item, "bottomHeight", 215.0f);
            p.activeSidebar = jint(item, "activeSidebar", 0);
            p.activeBottom = jint(item, "activeBottom", 0);
            p.builtin = false;
            if (!p.name.empty()) out.push_back(std::move(p));
        }
    } catch (...) {
        return false;
    }
    return true;
}

bool LayoutPresetManager::loadFromFile(const std::filesystem::path& filePath, zd::events::EventHub* pulse) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    std::vector<LayoutPreset> loaded;
    if (!fromJson(ss.str(), loaded)) {
        emitPulse(pulse, zd::events::EventSeverity::Warning, "LAYOUTS_LOAD_FAILED",
                  "Failed to parse layouts.json");
        return false;
    }
    for (auto& p : loaded) {
        auto it = std::find_if(presets_.begin(), presets_.end(),
                               [&](const LayoutPreset& e) { return e.id == p.id; });
        if (it != presets_.end()) *it = std::move(p);
        else presets_.push_back(std::move(p));
    }
    emitPulse(pulse, zd::events::EventSeverity::Info, "LAYOUTS_LOADED",
              "Loaded " + std::to_string(loaded.size()) + " custom layout preset(s)");
    return true;
}

bool LayoutPresetManager::saveToFile(const std::filesystem::path& filePath,
                                     zd::preservation::PreservationService& preservation,
                                     zd::resolver::OperationCoordinator& coordinator,
                                     zd::events::EventHub& pulse,
                                     std::string* errorOut) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Layout store leased";
        return false;
    }
    auto sr = preservation.atomicSave(filePath, toJson(presets_), "layouts-save");
    coordinator.release(lease);
    if (!sr.ok) {
        if (errorOut) *errorOut = sr.error;
        emitPulse(&pulse, zd::events::EventSeverity::Error, "LAYOUTS_SAVE_FAILED",
                  "Failed to save layouts.json");
        return false;
    }
    return true;
}

} // namespace zd::extensions
