// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "resolver/operation_coordinator.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

enum class AiOperationMode {
    Default, // Writes allowed, ask for commands
    Unrestricted // "YOLO" for AI Chat, "Turbo" for Antigravity, "Auto" for Qoder/Copilot
};

struct CliAgentSpec {
    std::string id;          // "zd.ai.antigravity", "zd.ai.qoder", "zd.ai.copilot"
    std::string displayName; // "Antigravity", "Qoder", "GitHub Copilot"
    std::string exeName;     // "agy", "qoder", "copilot"
    std::string acpArgs;     // e.g. "acp"
    std::string turboLabel;  // "Turbo", "Auto", "YOLO"
    std::string installHint;
    std::string loginCommand;
    std::string loginGuide;
    std::string tosNotice;
};

struct CliAgentStatus {
    std::string id;
    bool installed = false;
    bool validated = false;
    bool loggedInHint = false; // best-effort check; user can always refresh
    std::filesystem::path exePath;
    std::string version;
    std::string error;
};

/// Unified AI Chat & Subscription CLI Agent Suite (`zd.ai.chat`, `zd.ai.antigravity`,
/// `zd.ai.qoder`, `zd.ai.copilot`). Handles Foundry registration, Resolve deps,
/// bounded coordinator leases, Pulse notifications, and real CLI probing/validation.
class AiChatSuite {
  public:
    static constexpr const char* kExtensionId = "zd.ai.chat";
    static constexpr const char* kAntigravityId = "zd.ai.antigravity";
    static constexpr const char* kQoderId = "zd.ai.qoder";
    static constexpr const char* kCopilotId = "zd.ai.copilot";
    static constexpr const char* kResourceKey = "ai.chat.suite";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static std::vector<CliAgentSpec> subscriptionSpecs();
    static const CliAgentSpec* findSpec(const std::string& id);

    /// Probes PATH + standard install directories and validates the executable responds cleanly.
    CliAgentStatus probeCliAgent(const std::string& agentId,
                                 const std::string& manualOverridePath,
                                 zd::resolver::OperationCoordinator& coordinator,
                                 zd::events::EventHub* pulse = nullptr) const;

    /// Validates a user-selected manual executable path matches the expected CLI agent.
    static CliAgentStatus validateManualExe(const CliAgentSpec& spec,
                                            const std::filesystem::path& exePath);

    /// Runs silent install for supported CLI agents (e.g. winget / npm).
    bool installCliAgentSilent(const std::string& agentId,
                               zd::resolver::OperationCoordinator& coordinator,
                               zd::events::EventHub* pulse,
                               std::string& messageOut) const;

    static const char* unrestrictedModeLabel(const std::string& agentId);
};

} // namespace zd::extensions
