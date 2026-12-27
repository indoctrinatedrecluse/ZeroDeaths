// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace zd::extensions {

struct EnvProfile {
    std::string id;
    std::string name;
    std::map<std::string, std::string> vars;
    std::vector<std::string> pathPrepend;
    bool builtin = false;
};

/// Environment & Profile Switcher (`zd.env.profiles`).
class EnvProfileManager {
  public:
    static constexpr const char* kExtensionId = "zd.env.profiles";
    static constexpr const char* kResourceKey = "env.active";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);
    void seedBuiltins();

    const std::vector<EnvProfile>& profiles() const { return profiles_; }
    const std::string& activeId() const { return activeId_; }
    const EnvProfile* activeProfile() const;

    bool activateProfile(const std::string& id,
                         zd::resolver::OperationCoordinator& coordinator,
                         zd::events::EventHub& pulse,
                         bool applyToProcess = false,
                         std::string* errorOut = nullptr);

    bool upsertProfile(EnvProfile profile,
                       zd::resolver::OperationCoordinator& coordinator,
                       zd::events::EventHub& pulse,
                       std::string* errorOut = nullptr);

    bool removeProfile(const std::string& id,
                       zd::resolver::OperationCoordinator& coordinator,
                       zd::events::EventHub& pulse,
                       std::string* errorOut = nullptr);

    bool loadFromFile(const std::filesystem::path& filePath, zd::events::EventHub* pulse = nullptr);
    bool saveToFile(const std::filesystem::path& filePath,
                    zd::preservation::PreservationService& preservation,
                    zd::resolver::OperationCoordinator& coordinator,
                    zd::events::EventHub& pulse,
                    std::string* errorOut = nullptr) const;

    static std::string toJson(const std::vector<EnvProfile>& items, const std::string& activeId);
    static bool fromJson(const std::string& jsonText, std::vector<EnvProfile>& out, std::string& outActiveId);

  private:
    std::vector<EnvProfile> profiles_;
    std::string activeId_;
};

} // namespace zd::extensions
