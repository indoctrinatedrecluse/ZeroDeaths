// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/code_minimap.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace zd::extensions {

void CodeMinimap::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Live Code & Diagnostics Minimap";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"workspace.read"};
    m.provides = {"ui.minimap"};
    m.ownsTargets = {"code_minimap_panel"};
    m.priority = 53;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.minimap";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "MINIMAP_READY";
        ev.title = "Code & Diagnostics Minimap loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

MinimapSnapshot CodeMinimap::analyzeText(const std::string& text, const std::string& label) {
    MinimapSnapshot snap;
    snap.filePath = label;
    std::istringstream iss(text);
    std::string line;
    int lineNo = 0;
    bool inBlockComment = false;
    while (std::getline(iss, line) && lineNo < 8000) {
        ++lineNo;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        int indent = 0;
        while (indent < static_cast<int>(line.size()) && (line[indent] == ' ' || line[indent] == '\t')) {
            indent += (line[indent] == '\t') ? 4 : 1;
        }
        const std::string trimmed = (indent < static_cast<int>(line.size()))
            ? line.substr(static_cast<std::size_t>(std::min<int>(static_cast<int>(line.size()), indent)))
            : std::string{};

        MinimapLineKind kind = MinimapLineKind::Code;
        if (trimmed.empty()) {
            kind = MinimapLineKind::Empty;
        } else if (trimmed.find("TODO") != std::string::npos ||
                   trimmed.find("FIXME") != std::string::npos ||
                   trimmed.find("HACK") != std::string::npos ||
                   trimmed.find("BUG:") != std::string::npos) {
            kind = MinimapLineKind::TodoMarker;
            ++snap.todoLines;
        } else if (inBlockComment || trimmed.rfind("//", 0) == 0 || trimmed.rfind("/*", 0) == 0) {
            kind = MinimapLineKind::Comment;
            ++snap.commentLines;
            if (trimmed.find("/*") != std::string::npos && trimmed.find("*/") == std::string::npos) {
                inBlockComment = true;
            }
            if (trimmed.find("*/") != std::string::npos) inBlockComment = false;
        } else if (trimmed[0] == '#') {
            kind = MinimapLineKind::Preprocessor;
            ++snap.codeLines;
        } else if (trimmed.rfind("class ", 0) == 0 || trimmed.rfind("struct ", 0) == 0 ||
                   trimmed.rfind("namespace ", 0) == 0 || trimmed.rfind("void ", 0) == 0 ||
                   trimmed.rfind("enum ", 0) == 0 || trimmed.rfind("fn ", 0) == 0 ||
                   trimmed.rfind("def ", 0) == 0) {
            kind = MinimapLineKind::FunctionOrType;
            ++snap.codeLines;
        } else {
            ++snap.codeLines;
        }

        snap.lines.push_back({lineNo, indent, static_cast<int>(line.size()), kind});
    }
    snap.totalLines = lineNo;
    return snap;
}

MinimapSnapshot CodeMinimap::analyzeFile(const std::filesystem::path& filePath) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return analyzeText(ss.str(), filePath.string());
}

MinimapSnapshot CodeMinimap::analyzeFileWithLease(const std::filesystem::path& filePath,
                                                  zd::resolver::OperationCoordinator& coordinator,
                                                  zd::events::EventHub* pulse) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return {};
    auto snap = analyzeFile(filePath);
    coordinator.release(lease);
    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.minimap";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "MINIMAP_UPDATED";
        ev.title = "Minimap analyzed " + filePath.filename().string() + " (" + std::to_string(snap.totalLines) + " lines)";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return snap;
}

} // namespace zd::extensions
