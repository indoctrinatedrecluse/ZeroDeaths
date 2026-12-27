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

enum class MergeChoice {
    Undecided,
    Ours,
    Theirs,
    Base,
    Both
};

struct MergeConflictHunkInfo {
    int index = 0;
    int startLine = 0; // 1-based (first conflict marker line)
    int endLine = 0;   // 1-based (end marker line)
    std::string oursLabel;
    std::string theirsLabel;
    std::vector<std::string> oursLines;
    std::vector<std::string> baseLines;
    std::vector<std::string> theirsLines;
    bool hasBase = false;
};

struct MergeVcsInfo {
    bool isGit = false;
    bool isJj = false;
    std::string branch;
    std::vector<std::string> conflictedFiles;
};

/// Three-Way Merge Conflict Center (`zd.ui.merge_resolver`).
class MergeResolver {
  public:
    static constexpr const char* kExtensionId = "zd.ui.merge_resolver";
    static constexpr const char* kResourceKey = "ui.merge_resolver";
    static constexpr const char* kPulseSource = "ext.merge_resolver";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static std::vector<MergeConflictHunkInfo> inspectText(const std::string& text);
    static int countConflicts(const std::string& text);
    static const char* choiceLabel(MergeChoice choice);
    static std::string resolveAll(const std::string& text,
                                  const std::vector<MergeChoice>& choices,
                                  int* remainingOut = nullptr,
                                  std::string* errorOut = nullptr);

    bool loadFile(const std::filesystem::path& filePath,
                  std::string& outText,
                  zd::resolver::OperationCoordinator& coordinator,
                  zd::events::EventHub* pulse = nullptr,
                  std::string* errorOut = nullptr) const;

    bool applyResolution(const std::filesystem::path& filePath,
                         const std::string& expectedOriginal,
                         const std::vector<MergeChoice>& choices,
                         zd::preservation::PreservationService& preservation,
                         zd::resolver::OperationCoordinator& coordinator,
                         zd::events::EventHub* pulse = nullptr,
                         std::string* errorOut = nullptr) const;

    MergeVcsInfo detectVcs(const std::filesystem::path& workspace,
                           zd::resolver::OperationCoordinator& coordinator,
                           zd::events::EventHub* pulse = nullptr) const;

    bool markResolved(const std::filesystem::path& workspace,
                      const std::filesystem::path& filePath,
                      const std::string& vcsKind,
                      zd::resolver::OperationCoordinator& coordinator,
                      zd::events::EventHub* pulse = nullptr,
                      std::string* errorOut = nullptr) const;
};

} // namespace zd::extensions
