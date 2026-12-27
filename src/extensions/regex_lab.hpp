// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "resolver/operation_coordinator.hpp"

#include <string>
#include <vector>

namespace zd::extensions {

struct RegexLabMatch {
    std::size_t offset = 0;
    std::string fullMatch;
    std::vector<std::string> groups;
};

struct RegexLabResult {
    bool valid = true;
    std::string error;
    std::vector<RegexLabMatch> matches;
    std::string replaced;
};

/// Regex & Format Tester Lab (`zd.ui.regexlab`).
class RegexLab {
  public:
    static constexpr const char* kExtensionId = "zd.ui.regexlab";
    static constexpr const char* kResourceKey = "ui.regexlab";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static RegexLabResult evaluate(const std::string& pattern,
                                   const std::string& input,
                                   const std::string& replacement,
                                   bool caseSensitive,
                                   zd::resolver::OperationCoordinator* coordinator = nullptr,
                                   zd::events::EventHub* pulse = nullptr);
};

} // namespace zd::extensions
