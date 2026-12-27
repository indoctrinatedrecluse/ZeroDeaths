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

struct ScratchNote {
    std::string id;
    std::string title;
    std::string body;
};

/// Scratchpad & Quick Notes (`zd.ui.scratchpad`).
class ScratchpadManager {
  public:
    static constexpr const char* kExtensionId = "zd.ui.scratchpad";
    static constexpr const char* kResourceKey = "scratchpad.store";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);
    void seedDefault();

    const std::vector<ScratchNote>& all() const { return notes_; }

    bool upsertNote(ScratchNote note,
                    zd::resolver::OperationCoordinator& coordinator,
                    zd::events::EventHub& pulse,
                    std::string* errorOut = nullptr);
    bool removeNote(const std::string& id,
                    zd::resolver::OperationCoordinator& coordinator,
                    zd::events::EventHub& pulse,
                    std::string* errorOut = nullptr);

    bool loadFromFile(const std::filesystem::path& filePath, zd::events::EventHub* pulse = nullptr);
    bool saveToFile(const std::filesystem::path& filePath,
                    zd::preservation::PreservationService& preservation,
                    zd::resolver::OperationCoordinator& coordinator,
                    zd::events::EventHub& pulse,
                    std::string* errorOut = nullptr) const;

    static std::string toJson(const std::vector<ScratchNote>& items);
    static bool fromJson(const std::string& jsonText, std::vector<ScratchNote>& out);

  private:
    std::vector<ScratchNote> notes_;
};

} // namespace zd::extensions
