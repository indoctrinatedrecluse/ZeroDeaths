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

struct KeybindEntry {
    std::string commandId;
    std::string label;
    std::string chord; // e.g. "Ctrl+Shift+P", "F5", "Alt+O"
    std::string category;
};

struct KeybindConflict {
    std::string chord;
    std::vector<std::string> commandIds;
};

/// Keybind & Shortcut Remapper extension (`zd.ui.keybinds`).
class KeybindManager {
  public:
    static constexpr const char* kExtensionId = "zd.ui.keybinds";
    static constexpr const char* kResourceKey = "ui.keybinds.store";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);
    void seedDefaults();

    const std::vector<KeybindEntry>& all() const { return bindings_; }
    std::string chordFor(const std::string& commandId) const;
    std::vector<KeybindConflict> detectConflicts() const;
    std::string exportMarkdown() const;

    bool setChord(const std::string& commandId,
                  const std::string& newChord,
                  zd::resolver::OperationCoordinator& coordinator,
                  zd::events::EventHub& pulse,
                  std::string* errorOut = nullptr);

    void resetDefaults(zd::resolver::OperationCoordinator& coordinator,
                       zd::events::EventHub& pulse);

    bool loadFromFile(const std::filesystem::path& filePath,
                      zd::events::EventHub* pulse = nullptr);
    bool saveToFile(const std::filesystem::path& filePath,
                    zd::preservation::PreservationService& preservation,
                    zd::resolver::OperationCoordinator& coordinator,
                    zd::events::EventHub& pulse,
                    std::string* errorOut = nullptr) const;

    static std::string toJson(const std::vector<KeybindEntry>& items);
    static bool fromJson(const std::string& jsonText, std::vector<KeybindEntry>& out);

  private:
    std::vector<KeybindEntry> bindings_;
};

} // namespace zd::extensions
