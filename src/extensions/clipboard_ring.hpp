// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "resolver/operation_coordinator.hpp"

#include <string>
#include <vector>

namespace zd::extensions {

struct ClipboardRingItem {
    std::string text;
    std::string preview;
    bool pinned = false;
};

/// Clipboard Ring & Paste History (`zd.ui.clipboard_ring`).
class ClipboardRing {
  public:
    static constexpr const char* kExtensionId = "zd.ui.clipboard_ring";
    static constexpr const char* kResourceKey = "ui.clipboard.ring";
    static constexpr std::size_t kMaxItems = 30;

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    bool push(const std::string& text,
              zd::resolver::OperationCoordinator* coordinator = nullptr,
              zd::events::EventHub* pulse = nullptr);
    void togglePin(std::size_t index);
    void clearUnpinned();
    const std::vector<ClipboardRingItem>& items() const { return items_; }
    std::vector<std::size_t> filterIndices(const std::string& query) const;

  private:
    std::vector<ClipboardRingItem> items_;
};

} // namespace zd::extensions
