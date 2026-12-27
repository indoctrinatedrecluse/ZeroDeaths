// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/scratchpad.hpp"

#include "json.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace zd::extensions {

namespace {

using json = nlohmann::json;

void emitPulse(zd::events::EventHub* pulse,
               zd::events::EventSeverity sev,
               const std::string& code,
               const std::string& title) {
    if (!pulse) return;
    zd::events::PulseEvent ev;
    ev.source = "ext.scratchpad";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = sev;
    ev.code = code;
    ev.title = title;
    ev.message = title;
    ev.actions = {"inspect_extensions"};
    pulse->publish(std::move(ev));
}

} // namespace

void ScratchpadManager::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Scratchpad & Quick Notes";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"storage.scratchpad.read", "storage.scratchpad.write"};
    m.provides = {"ui.scratchpad"};
    m.ownsTargets = {"scratchpad_store"};
    m.priority = 51;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (notes_.empty()) seedDefault();
    emitPulse(pulse, zd::events::EventSeverity::Info, "SCRATCHPAD_READY",
              "Scratchpad loaded (" + std::to_string(notes_.size()) + " note(s))");
}

void ScratchpadManager::seedDefault() {
    notes_ = {
        {"note.1", "Quick Notes",
         "# Zero Deaths Scratchpad\n\n- Jot down debugging findings, compiler flags, or test commands.\n- Saved atomically with WAL backups.\n"},
    };
}

bool ScratchpadManager::upsertNote(ScratchNote note,
                                   zd::resolver::OperationCoordinator& coordinator,
                                   zd::events::EventHub& pulse,
                                   std::string* errorOut) {
    if (note.title.empty()) {
        if (errorOut) *errorOut = "Note title is required";
        return false;
    }
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Scratchpad store is currently leased";
        return false;
    }
    if (note.id.empty()) {
        note.id = "note." + std::to_string(notes_.size() + 1);
    }
    auto it = std::find_if(notes_.begin(), notes_.end(),
                           [&](const ScratchNote& n) { return n.id == note.id; });
    if (it != notes_.end()) *it = note;
    else notes_.push_back(note);
    coordinator.release(lease);
    emitPulse(&pulse, zd::events::EventSeverity::Success, "SCRATCHPAD_SAVED",
              "Updated note: " + note.title);
    return true;
}

bool ScratchpadManager::removeNote(const std::string& id,
                                   zd::resolver::OperationCoordinator& coordinator,
                                   zd::events::EventHub& pulse,
                                   std::string* errorOut) {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Scratchpad store leased";
        return false;
    }
    auto it = std::find_if(notes_.begin(), notes_.end(),
                           [&](const ScratchNote& n) { return n.id == id; });
    if (it == notes_.end()) {
        coordinator.release(lease);
        if (errorOut) *errorOut = "Note not found";
        return false;
    }
    const std::string t = it->title;
    notes_.erase(it);
    coordinator.release(lease);
    emitPulse(&pulse, zd::events::EventSeverity::Info, "SCRATCHPAD_REMOVED",
              "Deleted note: " + t);
    return true;
}

std::string ScratchpadManager::toJson(const std::vector<ScratchNote>& items) {
    json arr = json::array();
    for (const auto& n : items) {
        arr.push_back({{"id", n.id}, {"title", n.title}, {"body", n.body}});
    }
    return json({{"version", 1}, {"notes", arr}}).dump(2);
}

bool ScratchpadManager::fromJson(const std::string& jsonText, std::vector<ScratchNote>& out) {
    json doc = json::parse(jsonText, nullptr, false);
    if (doc.is_discarded() || !doc.is_object() || !doc.contains("notes") || !doc["notes"].is_array()) {
        return false;
    }
    out.clear();
    for (const auto& item : doc["notes"]) {
        if (!item.is_object()) continue;
        ScratchNote n;
        n.id = item.value("id", std::string{});
        n.title = item.value("title", std::string{});
        n.body = item.value("body", std::string{});
        if (!n.title.empty()) out.push_back(std::move(n));
    }
    return true;
}

bool ScratchpadManager::loadFromFile(const std::filesystem::path& filePath, zd::events::EventHub* pulse) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    std::vector<ScratchNote> loaded;
    if (!fromJson(ss.str(), loaded)) {
        emitPulse(pulse, zd::events::EventSeverity::Warning, "SCRATCHPAD_LOAD_FAILED",
                  "Failed to parse scratchpad.json");
        return false;
    }
    if (!loaded.empty()) notes_ = std::move(loaded);
    emitPulse(pulse, zd::events::EventSeverity::Info, "SCRATCHPAD_LOADED",
              "Loaded " + std::to_string(notes_.size()) + " note(s)");
    return true;
}

bool ScratchpadManager::saveToFile(const std::filesystem::path& filePath,
                                   zd::preservation::PreservationService& preservation,
                                   zd::resolver::OperationCoordinator& coordinator,
                                   zd::events::EventHub& pulse,
                                   std::string* errorOut) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Scratchpad store leased";
        return false;
    }
    auto sr = preservation.atomicSave(filePath, toJson(notes_), "scratchpad-save");
    coordinator.release(lease);
    if (!sr.ok) {
        if (errorOut) *errorOut = sr.error;
        emitPulse(&pulse, zd::events::EventSeverity::Error, "SCRATCHPAD_SAVE_FAILED",
                  "Failed to save scratchpad.json");
        return false;
    }
    return true;
}

} // namespace zd::extensions
