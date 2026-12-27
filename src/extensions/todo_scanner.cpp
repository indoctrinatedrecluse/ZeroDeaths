// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/todo_scanner.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace zd::extensions {

namespace {

bool isCodeExtension(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    static const char* kExts[] = {
        ".cpp", ".cc", ".cxx", ".c", ".hpp", ".hh", ".hxx", ".h",
        ".rs", ".cmake", ".ps1", ".sh", ".lua", ".md", ".txt", ".py"
    };
    for (const char* e : kExts) {
        if (ext == e) return true;
    }
    return p.filename() == "CMakeLists.txt";
}

bool isWordBoundary(char c) {
    return !std::isalnum(static_cast<unsigned char>(c)) && c != '_';
}

} // namespace

void TodoScanner::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "TODO / FIXME / HACK Explorer";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"workspace.read", "diagnostics.publish"};
    m.provides = {"ui.todos"};
    m.ownsTargets = {"todo_panel"};
    m.priority = 58;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.todos";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "TODOS_READY";
        ev.title = "TODO / FIXME Explorer loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

std::vector<TodoItem> TodoScanner::scanText(const std::string& text,
                                            const std::string& file,
                                            const std::string& relPath) {
    static const char* kTags[] = {"FIXME", "BUG", "HACK", "TODO", "NOTE", "XXX"};
    std::vector<TodoItem> out;
    std::istringstream iss(text);
    std::string line;
    int lineNo = 0;
    while (std::getline(iss, line)) {
        ++lineNo;
        for (const char* tag : kTags) {
            const std::size_t tlen = std::char_traits<char>::length(tag);
            const std::size_t pos = line.find(tag);
            if (pos == std::string::npos) continue;
            const bool leftOk = (pos == 0) || isWordBoundary(line[pos - 1]);
            const bool rightOk = (pos + tlen >= line.size()) || isWordBoundary(line[pos + tlen]);
            if (!leftOk || !rightOk) continue;

            // Require comment context or colon nearby to reduce false positives in prose/code
            const bool afterColon = (pos + tlen < line.size()) &&
                                    (line[pos + tlen] == ':' || line[pos + tlen] == '(' || line[pos + tlen] == ' ');
            const bool inComment = (line.find("//") < pos) || (line.find("/*") < pos) || (line.find('#') < pos);
            if (!inComment && !afterColon) continue;

            std::string snippet = line.substr(pos);
            if (snippet.size() > 140) snippet.resize(140);
            out.push_back({tag, file, relPath, lineNo, std::move(snippet)});
            break;
        }
    }
    return out;
}

std::vector<TodoItem> TodoScanner::scanFiles(const std::filesystem::path& workspaceRoot,
                                             const std::vector<std::filesystem::path>& files,
                                             zd::resolver::OperationCoordinator& coordinator,
                                             zd::events::EventHub* pulse) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return {};

    std::vector<TodoItem> results;
    std::error_code ec;
    for (const auto& fp : files) {
        if (!isCodeExtension(fp)) continue;
        // Skip third_party/huge generated directories when scanning the repo root
        const std::string s = fp.generic_string();
        if (s.find("/third_party/") != std::string::npos) continue;
        std::ifstream in(fp, std::ios::binary);
        if (!in) continue;
        std::ostringstream ss;
        ss << in.rdbuf();
        const std::string rel = workspaceRoot.empty()
                                    ? fp.filename().string()
                                    : std::filesystem::relative(fp, workspaceRoot, ec).generic_string();
        auto found = scanText(ss.str(), fp.string(), rel);
        results.insert(results.end(),
                       std::make_move_iterator(found.begin()),
                       std::make_move_iterator(found.end()));
        if (results.size() >= 1000) break;
    }
    coordinator.release(lease);

    if (pulse) {
        const auto sum = summarize(results);
        zd::events::PulseEvent ev;
        ev.source = "ext.todos";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = (sum.fixmeCount + sum.bugCount > 0) ? zd::events::EventSeverity::Warning
                                                          : zd::events::EventSeverity::Info;
        ev.code = "TODOS_SCANNED";
        ev.title = "TODO scan: " + std::to_string(sum.total) + " marker(s) (" +
                   std::to_string(sum.fixmeCount + sum.bugCount) + " FIXME/BUG)";
        ev.dedupKey = "ext.todos.scan";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return results;
}

TodoScanSummary TodoScanner::summarize(const std::vector<TodoItem>& items) {
    TodoScanSummary s;
    s.total = static_cast<int>(items.size());
    for (const auto& it : items) {
        if (it.tag == "TODO") ++s.todoCount;
        else if (it.tag == "FIXME") ++s.fixmeCount;
        else if (it.tag == "BUG") ++s.bugCount;
        else if (it.tag == "HACK" || it.tag == "XXX") ++s.hackCount;
        else if (it.tag == "NOTE") ++s.noteCount;
    }
    return s;
}

} // namespace zd::extensions
