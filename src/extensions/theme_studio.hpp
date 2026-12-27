// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"

#include <array>
#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

struct ThemePreset {
    std::string id;
    std::string name;
    std::array<float, 4> accent{0.831f, 0.200f, 0.267f, 1.0f};      // crimson default
    std::array<float, 4> accentHover{0.941f, 0.290f, 0.361f, 1.0f};
    std::array<float, 4> bgPanel{0.075f, 0.090f, 0.125f, 1.0f};
    std::array<float, 4> bgChild{0.051f, 0.063f, 0.090f, 1.0f};
    std::array<float, 4> text{0.918f, 0.894f, 0.843f, 1.0f};
    float frameRounding = 4.0f;
};

/// Theme & Accent Studio extension (`zd.ui.themes`).
class ThemeStudio {
  public:
    static constexpr const char* kExtensionId = "zd.ui.themes";
    static constexpr const char* kResourceKey = "ui.theme.store";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);
    void seedPresets();

    const std::vector<ThemePreset>& presets() const { return presets_; }
    const ThemePreset& active() const { return active_; }

    bool applyPreset(const std::string& presetId,
                     zd::resolver::OperationCoordinator& coordinator,
                     zd::events::EventHub& pulse,
                     std::string* errorOut = nullptr);

    bool setCustom(ThemePreset custom,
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

    static std::string toJson(const ThemePreset& t);
    static bool fromJson(const std::string& jsonText, ThemePreset& out);

  private:
    std::vector<ThemePreset> presets_;
    ThemePreset active_;
};

} // namespace zd::extensions
