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

struct LayoutPreset {
    std::string id;
    std::string name;
    bool sidebarOpen = true;
    bool bottomOpen = false;
    float sidebarWidth = 310.0f;
    float bottomHeight = 215.0f;
    int activeSidebar = 0;
    int activeBottom = 0;
    bool builtin = false;
};

/// Session & Layout Presets (`zd.ui.layouts`).
class LayoutPresetManager {
  public:
    static constexpr const char* kExtensionId = "zd.ui.layouts";
    static constexpr const char* kResourceKey = "ui.layout.store";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);
    void seedBuiltins();

    const std::vector<LayoutPreset>& all() const { return presets_; }
    const LayoutPreset* find(const std::string& id) const;

    bool upsertPreset(LayoutPreset preset,
                      zd::resolver::OperationCoordinator& coordinator,
                      zd::events::EventHub& pulse,
                      std::string* errorOut = nullptr);
    bool removePreset(const std::string& id,
                      zd::resolver::OperationCoordinator& coordinator,
                      zd::events::EventHub& pulse,
                      std::string* errorOut = nullptr);

    bool loadFromFile(const std::filesystem::path& filePath, zd::events::EventHub* pulse = nullptr);
    bool saveToFile(const std::filesystem::path& filePath,
                    zd::preservation::PreservationService& preservation,
                    zd::resolver::OperationCoordinator& coordinator,
                    zd::events::EventHub& pulse,
                    std::string* errorOut = nullptr) const;

    static std::string toJson(const std::vector<LayoutPreset>& items);
    static bool fromJson(const std::string& jsonText, std::vector<LayoutPreset>& out);

  private:
    std::vector<LayoutPreset> presets_;
};

} // namespace zd::extensions
