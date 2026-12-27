// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/theme_studio.hpp"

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
    ev.source = "ext.themes";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = sev;
    ev.code = code;
    ev.title = title;
    ev.message = title;
    ev.dedupKey = "ext.themes." + code;
    ev.actions = {"inspect_extensions"};
    pulse->publish(std::move(ev));
}

json colorToJson(const std::array<float, 4>& c) {
    return json::array({c[0], c[1], c[2], c[3]});
}

bool jsonToColor(const json& j, std::array<float, 4>& out) {
    if (!j.is_array() || j.size() != 4) return false;
    for (int i = 0; i < 4; ++i) {
        if (!j[i].is_number()) return false;
        out[i] = std::clamp(j[i].get<float>(), 0.0f, 1.0f);
    }
    return true;
}

} // namespace

void ThemeStudio::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Theme & Accent Studio";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"ui.theme.apply", "storage.theme.read", "storage.theme.write"};
    m.provides = {"ui.theme"};
    m.ownsTargets = {"theme_provider"};
    m.priority = 56;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    seedPresets();
    emitPulse(pulse, zd::events::EventSeverity::Info, "THEMES_READY",
              "Theme Studio loaded (" + std::to_string(presets_.size()) + " preset(s))");
}

void ThemeStudio::seedPresets() {
    presets_ = {
        {"skull_obsidian", "Skull Obsidian (Default)",
         {0.831f, 0.200f, 0.267f, 1.0f}, {0.941f, 0.290f, 0.361f, 1.0f},
         {0.075f, 0.090f, 0.125f, 1.0f}, {0.051f, 0.063f, 0.090f, 1.0f},
         {0.918f, 0.894f, 0.843f, 1.0f}, 4.0f},
        {"crimson_crypt", "Crimson Crypt",
         {0.920f, 0.145f, 0.215f, 1.0f}, {1.000f, 0.280f, 0.330f, 1.0f},
         {0.090f, 0.055f, 0.070f, 1.0f}, {0.055f, 0.032f, 0.042f, 1.0f},
         {0.955f, 0.898f, 0.878f, 1.0f}, 3.0f},
        {"abyssal_cyan", "Abyssal Cyan",
         {0.180f, 0.720f, 0.840f, 1.0f}, {0.320f, 0.840f, 0.940f, 1.0f},
         {0.055f, 0.090f, 0.125f, 1.0f}, {0.035f, 0.060f, 0.088f, 1.0f},
         {0.878f, 0.935f, 0.955f, 1.0f}, 5.0f},
        {"wraith_emerald", "Wraith Emerald",
         {0.210f, 0.760f, 0.490f, 1.0f}, {0.340f, 0.880f, 0.610f, 1.0f},
         {0.060f, 0.095f, 0.082f, 1.0f}, {0.038f, 0.062f, 0.052f, 1.0f},
         {0.880f, 0.940f, 0.900f, 1.0f}, 4.0f},
        {"gilded_iron", "Gilded Iron",
         {0.880f, 0.675f, 0.240f, 1.0f}, {0.960f, 0.785f, 0.360f, 1.0f},
         {0.085f, 0.082f, 0.092f, 1.0f}, {0.055f, 0.052f, 0.060f, 1.0f},
         {0.935f, 0.905f, 0.825f, 1.0f}, 4.0f},
        {"bone_steel", "Bone & Steel",
         {0.580f, 0.680f, 0.840f, 1.0f}, {0.720f, 0.810f, 0.950f, 1.0f},
         {0.095f, 0.105f, 0.125f, 1.0f}, {0.065f, 0.072f, 0.088f, 1.0f},
         {0.945f, 0.935f, 0.910f, 1.0f}, 6.0f},
    };
    active_ = presets_.front();
}

bool ThemeStudio::applyPreset(const std::string& presetId,
                              zd::resolver::OperationCoordinator& coordinator,
                              zd::events::EventHub& pulse,
                              std::string* errorOut) {
    auto it = std::find_if(presets_.begin(), presets_.end(),
                           [&](const ThemePreset& p) { return p.id == presetId; });
    if (it == presets_.end()) {
        if (errorOut) *errorOut = "Unknown theme preset: " + presetId;
        return false;
    }
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Theme store is currently leased";
        return false;
    }
    active_ = *it;
    coordinator.release(lease);
    emitPulse(&pulse, zd::events::EventSeverity::Success, "THEME_APPLIED",
              "Applied theme: " + active_.name);
    return true;
}

bool ThemeStudio::setCustom(ThemePreset custom,
                            zd::resolver::OperationCoordinator& coordinator,
                            zd::events::EventHub& pulse,
                            std::string* errorOut) {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Theme store leased";
        return false;
    }
    if (custom.id.empty()) custom.id = "custom";
    if (custom.name.empty()) custom.name = "Custom Theme";
    custom.frameRounding = std::clamp(custom.frameRounding, 0.0f, 10.0f);
    active_ = std::move(custom);
    coordinator.release(lease);
    emitPulse(&pulse, zd::events::EventSeverity::Success, "THEME_APPLIED",
              "Applied custom theme: " + active_.name);
    return true;
}

std::string ThemeStudio::toJson(const ThemePreset& t) {
    return json({
        {"version", 1},
        {"id", t.id},
        {"name", t.name},
        {"accent", colorToJson(t.accent)},
        {"accentHover", colorToJson(t.accentHover)},
        {"bgPanel", colorToJson(t.bgPanel)},
        {"bgChild", colorToJson(t.bgChild)},
        {"text", colorToJson(t.text)},
        {"frameRounding", t.frameRounding},
    }).dump(2);
}

bool ThemeStudio::fromJson(const std::string& jsonText, ThemePreset& out) {
    json doc = json::parse(jsonText, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) return false;
    try {
        out.id = (doc.contains("id") && doc["id"].is_string())
                     ? doc["id"].get<std::string>() : std::string{"custom"};
        out.name = (doc.contains("name") && doc["name"].is_string())
                       ? doc["name"].get<std::string>() : std::string{"Custom Theme"};
        if (doc.contains("accent")) jsonToColor(doc["accent"], out.accent);
        if (doc.contains("accentHover")) jsonToColor(doc["accentHover"], out.accentHover);
        if (doc.contains("bgPanel")) jsonToColor(doc["bgPanel"], out.bgPanel);
        if (doc.contains("bgChild")) jsonToColor(doc["bgChild"], out.bgChild);
        if (doc.contains("text")) jsonToColor(doc["text"], out.text);
        const float rounding = (doc.contains("frameRounding") && doc["frameRounding"].is_number())
                                   ? doc["frameRounding"].get<float>() : 4.0f;
        out.frameRounding = std::clamp(rounding, 0.0f, 10.0f);
    } catch (...) {
        return false;
    }
    return true;
}

bool ThemeStudio::loadFromFile(const std::filesystem::path& filePath, zd::events::EventHub* pulse) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    ThemePreset loaded = active_;
    if (!fromJson(ss.str(), loaded)) {
        emitPulse(pulse, zd::events::EventSeverity::Warning, "THEME_LOAD_FAILED",
                  "Failed to parse theme.json");
        return false;
    }
    active_ = std::move(loaded);
    emitPulse(pulse, zd::events::EventSeverity::Info, "THEME_LOADED",
              "Loaded theme: " + active_.name);
    return true;
}

bool ThemeStudio::saveToFile(const std::filesystem::path& filePath,
                             zd::preservation::PreservationService& preservation,
                             zd::resolver::OperationCoordinator& coordinator,
                             zd::events::EventHub& pulse,
                             std::string* errorOut) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Theme store leased";
        return false;
    }
    auto sr = preservation.atomicSave(filePath, toJson(active_), "theme-save");
    coordinator.release(lease);
    if (!sr.ok) {
        if (errorOut) *errorOut = sr.error;
        emitPulse(&pulse, zd::events::EventSeverity::Error, "THEME_SAVE_FAILED",
                  "Failed to save theme.json");
        return false;
    }
    return true;
}

} // namespace zd::extensions
