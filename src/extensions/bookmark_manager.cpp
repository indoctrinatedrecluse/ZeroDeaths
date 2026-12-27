// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/bookmark_manager.hpp"

#include "json.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace zd::extensions {

namespace {

using json = nlohmann::json;

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

void emitPulse(zd::events::EventHub* pulse,
               zd::events::EventSeverity sev,
               const std::string& code,
               const std::string& title,
               const std::string& file = {},
               int line = 0) {
    if (!pulse) return;
    zd::events::PulseEvent ev;
    ev.source = "ext.bookmarks";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = sev;
    ev.code = code;
    ev.title = title;
    ev.message = title;
    ev.resourceFile = file;
    ev.resourceLine = line;
    ev.actions = file.empty() ? std::vector<std::string>{"inspect_extensions"}
                              : std::vector<std::string>{"open_source", "inspect_extensions"};
    pulse->publish(std::move(ev));
}

} // namespace

void BookmarkManager::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Bookmarks & Breakpoint Presets";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"editor.navigate", "debug.breakpoints.write", "storage.bookmarks.read", "storage.bookmarks.write"};
    m.requiresExtensions = {{"zd.debug.lldb", "", true, false}};
    m.provides = {"editor.bookmarks"};
    m.ownsTargets = {"bookmark_store"};
    m.priority = 61;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    emitPulse(pulse, zd::events::EventSeverity::Info, "BOOKMARKS_READY",
              "Bookmarks extension loaded");
}

std::vector<BookmarkEntry> BookmarkManager::filter(const std::string& query) const {
    if (query.empty()) return bookmarks_;
    const std::string q = toLower(query);
    std::vector<BookmarkEntry> out;
    for (const auto& b : bookmarks_) {
        const std::string hay = toLower(b.file + " " + b.label + " " + b.group);
        if (hay.find(q) != std::string::npos) out.push_back(b);
    }
    return out;
}

bool BookmarkManager::toggle(const std::string& file,
                             int line,
                             const std::string& label,
                             zd::resolver::OperationCoordinator& coordinator,
                             zd::events::EventHub& pulse,
                             bool* addedOut,
                             std::string* errorOut) {
    if (file.empty() || line <= 0) {
        if (errorOut) *errorOut = "Invalid file or line for bookmark";
        return false;
    }
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Bookmark store is currently leased";
        emitPulse(&pulse, zd::events::EventSeverity::Warning, "BOOKMARKS_LEASE_BUSY",
                  "Bookmark store is currently leased");
        return false;
    }

    const std::string key = toLower(file);
    auto it = std::find_if(bookmarks_.begin(), bookmarks_.end(), [&](const BookmarkEntry& b) {
        return b.line == line && toLower(b.file) == key;
    });
    if (it != bookmarks_.end()) {
        const std::string oldLbl = it->label;
        bookmarks_.erase(it);
        coordinator.release(lease);
        if (addedOut) *addedOut = false;
        emitPulse(&pulse, zd::events::EventSeverity::Info, "BOOKMARK_REMOVED",
                  "Removed bookmark: " + oldLbl, file, line);
        return true;
    }

    BookmarkEntry entry;
    entry.id = "bm." + std::to_string(bookmarks_.size() + 1) + "." + std::to_string(line);
    entry.file = file;
    entry.line = line;
    entry.label = label.empty()
                      ? (std::filesystem::path(file).filename().string() + ":" + std::to_string(line))
                      : label;
    bookmarks_.push_back(entry);
    coordinator.release(lease);
    if (addedOut) *addedOut = true;
    emitPulse(&pulse, zd::events::EventSeverity::Success, "BOOKMARK_ADDED",
              "Pinned bookmark: " + entry.label, file, line);
    return true;
}

bool BookmarkManager::remove(const std::string& id,
                             zd::resolver::OperationCoordinator& coordinator,
                             zd::events::EventHub& pulse,
                             std::string* errorOut) {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Bookmark store leased";
        return false;
    }
    auto it = std::find_if(bookmarks_.begin(), bookmarks_.end(),
                           [&](const BookmarkEntry& b) { return b.id == id; });
    if (it == bookmarks_.end()) {
        coordinator.release(lease);
        if (errorOut) *errorOut = "Bookmark not found";
        return false;
    }
    const std::string lbl = it->label;
    bookmarks_.erase(it);
    coordinator.release(lease);
    emitPulse(&pulse, zd::events::EventSeverity::Info, "BOOKMARK_REMOVED",
              "Removed bookmark: " + lbl);
    return true;
}

std::string BookmarkManager::toJson(const std::vector<BookmarkEntry>& items) {
    json arr = json::array();
    for (const auto& b : items) {
        arr.push_back({
            {"id", b.id},
            {"file", b.file},
            {"line", b.line},
            {"label", b.label},
            {"group", b.group},
        });
    }
    return json({{"version", 1}, {"bookmarks", arr}}).dump(2);
}

bool BookmarkManager::fromJson(const std::string& jsonText, std::vector<BookmarkEntry>& out) {
    json doc = json::parse(jsonText, nullptr, false);
    if (doc.is_discarded() || !doc.is_object() || !doc.contains("bookmarks") || !doc["bookmarks"].is_array()) {
        return false;
    }
    out.clear();
    for (const auto& item : doc["bookmarks"]) {
        if (!item.is_object()) continue;
        BookmarkEntry b;
        b.id = item.value("id", std::string{});
        b.file = item.value("file", std::string{});
        b.line = item.value("line", 1);
        b.label = item.value("label", std::string{});
        b.group = item.value("group", std::string{"default"});
        if (!b.file.empty() && b.line > 0) out.push_back(std::move(b));
    }
    return true;
}

bool BookmarkManager::loadFromFile(const std::filesystem::path& filePath, zd::events::EventHub* pulse) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    std::vector<BookmarkEntry> loaded;
    if (!fromJson(ss.str(), loaded)) {
        emitPulse(pulse, zd::events::EventSeverity::Warning, "BOOKMARKS_LOAD_FAILED",
                  "Failed to parse bookmarks.json");
        return false;
    }
    bookmarks_ = std::move(loaded);
    emitPulse(pulse, zd::events::EventSeverity::Info, "BOOKMARKS_LOADED",
              "Loaded " + std::to_string(bookmarks_.size()) + " bookmark(s)");
    return true;
}

bool BookmarkManager::saveToFile(const std::filesystem::path& filePath,
                                 zd::preservation::PreservationService& preservation,
                                 zd::resolver::OperationCoordinator& coordinator,
                                 zd::events::EventHub& pulse,
                                 std::string* errorOut) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Bookmark store leased";
        return false;
    }
    auto sr = preservation.atomicSave(filePath, toJson(bookmarks_), "bookmarks-save");
    coordinator.release(lease);
    if (!sr.ok) {
        if (errorOut) *errorOut = sr.error;
        emitPulse(&pulse, zd::events::EventSeverity::Error, "BOOKMARKS_SAVE_FAILED",
                  "Failed to save bookmarks.json");
        return false;
    }
    return true;
}

} // namespace zd::extensions
