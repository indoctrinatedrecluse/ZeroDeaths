// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/clipboard_ring.hpp"

#include <algorithm>
#include <cctype>

namespace zd::extensions {

namespace {

std::string makePreview(const std::string& text) {
    std::string p;
    p.reserve(68);
    for (char c : text) {
        if (c == '\r' || c == '\n' || c == '\t') {
            if (!p.empty() && p.back() != ' ') p.push_back(' ');
        } else {
            p.push_back(c);
        }
        if (p.size() >= 64) {
            p += "...";
            break;
        }
    }
    return p;
}

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

} // namespace

void ClipboardRing::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Clipboard Ring & Paste History";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"ui.clipboard.read", "ui.clipboard.write"};
    m.provides = {"ui.clipboard_ring"};
    m.ownsTargets = {"clipboard_ring_panel"};
    m.priority = 41;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.clipboard_ring";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "CLIPBOARD_RING_READY";
        ev.title = "Clipboard Ring loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

bool ClipboardRing::push(const std::string& text,
                         zd::resolver::OperationCoordinator* coordinator,
                         zd::events::EventHub* pulse) {
    if (text.empty()) return false;
    if (!items_.empty() && items_.front().text == text) return false;

    zd::resolver::LeaseToken lease;
    if (coordinator) {
        lease = coordinator->tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
        if (!lease.valid()) return false;
    }

    auto it = std::find_if(items_.begin(), items_.end(),
                           [&](const ClipboardRingItem& e) { return e.text == text; });
    bool wasPinned = false;
    if (it != items_.end()) {
        wasPinned = it->pinned;
        items_.erase(it);
    }
    items_.insert(items_.begin(), {text, makePreview(text), wasPinned});
    while (items_.size() > kMaxItems) {
        auto rm = std::find_if(items_.rbegin(), items_.rend(),
                               [](const ClipboardRingItem& e) { return !e.pinned; });
        if (rm == items_.rend()) break;
        items_.erase(std::next(rm).base());
    }

    if (coordinator && lease.valid()) coordinator->release(lease);
    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.clipboard_ring";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "CLIPBOARD_CAPTURED";
        ev.title = "Captured clipboard item (" + std::to_string(items_.size()) + " in ring)";
        ev.dedupKey = "ext.clipboard.ring";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return true;
}

void ClipboardRing::togglePin(std::size_t index) {
    if (index < items_.size()) items_[index].pinned = !items_[index].pinned;
}

void ClipboardRing::clearUnpinned() {
    items_.erase(std::remove_if(items_.begin(), items_.end(),
                                [](const ClipboardRingItem& e) { return !e.pinned; }),
                 items_.end());
}

std::vector<std::size_t> ClipboardRing::filterIndices(const std::string& query) const {
    const std::string q = toLower(query);
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < items_.size(); ++i) {
        if (q.empty() || toLower(items_[i].text).find(q) != std::string::npos) {
            out.push_back(i);
        }
    }
    return out;
}

} // namespace zd::extensions
