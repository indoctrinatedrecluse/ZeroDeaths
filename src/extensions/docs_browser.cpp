// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/docs_browser.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace zd::extensions {

namespace {

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string readSnippetFile(const std::filesystem::path& p, std::size_t maxBytes = 8192) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::string buf(maxBytes, '\0');
    in.read(buf.data(), static_cast<std::streamsize>(maxBytes));
    buf.resize(static_cast<std::size_t>(in.gcount()));
    return buf;
}

} // namespace

void DocsBrowser::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Searchable Documentation Browser";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"workspace.read"};
    m.provides = {"docs.browser"};
    m.ownsTargets = {"docs_browser_panel"};
    m.priority = 45;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    seedBuiltins();
    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.docs_browser";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "DOCS_BROWSER_READY";
        ev.title = "Documentation Browser loaded (" + std::to_string(entries_.size()) + " topics)";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

void DocsBrowser::seedBuiltins() {
    entries_ = {
        // STL
        {"stl.unique_ptr", "std::unique_ptr / std::make_unique", "STL",
         "Exclusive-ownership smart pointer with zero runtime overhead.",
         "Automatically destroys the owned object when leaving scope. Prefer std::make_unique<T>(args...) over raw new.",
         "auto ptr = std::make_unique<Widget>(42);\nptr->render();\n", ""},
        {"stl.shared_ptr", "std::shared_ptr / std::weak_ptr", "STL",
         "Reference-counted shared ownership pointer and non-owning observer.",
         "Use std::weak_ptr to break ownership cycles between objects.",
         "auto s = std::make_shared<Node>();\nstd::weak_ptr<Node> w = s;\nif (auto locked = w.lock()) { /* alive */ }\n", ""},
        {"stl.span", "std::span<T>", "STL",
         "Non-owning contiguous sequence view (C++20).",
         "Avoids copying vectors/arrays when passing read/write slices to functions.",
         "void process(std::span<const int> data) {\n    for (int v : data) { /* ... */ }\n}\n", ""},
        {"stl.optional", "std::optional<T>", "STL",
         "Represents a value that may or may not be present (C++17+).",
         "Use value_or(fallback) or check has_value() before dereferencing.",
         "std::optional<int> parse(std::string_view s);\nint n = parse(\"42\").value_or(0);\n", ""},
        {"stl.filesystem", "std::filesystem", "STL",
         "Portable path manipulation, directory iteration, and file checks (C++17+).",
         "Prefer passing std::error_code to avoid throwing exceptions on missing paths.",
         "std::error_code ec;\nif (std::filesystem::is_regular_file(p, ec)) { /* ok */ }\n", ""},
        {"stl.ranges", "std::ranges & views", "STL",
         "Composable range algorithms and lazy adaptors (C++20).",
         "Filter and transform sequences without allocating intermediate vectors.",
         "auto evens = nums | std::views::filter([](int x){ return x % 2 == 0; });\n", ""},
        {"stl.format", "std::format", "STL",
         "Type-safe Python-style string formatting (C++20).",
         "Faster and safer than sprintf/iostreams for structured text formatting.",
         "std::string msg = std::format(\"{}: {} ms\", name, elapsed);\n", ""},
        // Concurrency
        {"con.jthread", "std::jthread & std::stop_token", "Concurrency",
         "RAII cooperatively cancellable thread (C++20).",
         "Automatically requests stop and joins on destruction — eliminates forgotten join() bugs.",
         "std::jthread worker([](std::stop_token st) {\n    while (!st.stop_requested()) { /* work */ }\n});\n", ""},
        {"con.lock_guard", "std::lock_guard / std::scoped_lock", "Concurrency",
         "Exception-safe RAII mutex locking.",
         "Use std::scoped_lock(m1, m2) to lock multiple mutexes without deadlock.",
         "std::lock_guard<std::mutex> lock(mu_);\nsharedData_.push_back(item);\n", ""},
        {"con.atomic", "std::atomic<T>", "Concurrency",
         "Lock-free atomic operations for flags and counters.",
         "Prefer memory_order_relaxed for simple counters and acquire/release for handoff flags.",
         "std::atomic<bool> ready{false};\nready.store(true, std::memory_order_release);\n", ""},
        // CMake
        {"cm.presets", "CMakePresets.json", "CMake",
         "Standardized configure, build, and test profiles.",
         "Zero Deaths discovers presets automatically and feeds compile_commands.json to clangd.",
         "cmake --preset win-x64-release\ncmake --build --preset win-x64-release\nctest --preset win-x64-release\n", ""},
        {"cm.file_api", "CMake File API & compile_commands.json", "CMake",
         "Machine-readable target, include path, and compiler flag metadata.",
         "Enable CMAKE_EXPORT_COMPILE_COMMANDS ON so clangd, clang-tidy, and Include Manager stay accurate.",
         "set(CMAKE_EXPORT_COMPILE_COMMANDS ON)\n", ""},
        {"cm.sanitizers", "Sanitizers (ASan / UBSan / TSan)", "CMake",
         "Runtime memory, UB, and race detectors.",
         "Use Explorer -> Run File w/ ASan + UBSan or CMake presets to catch UB immediately.",
         "-fsanitize=address,undefined -fno-omit-frame-pointer -g\n", ""},
        // VCS
        {"vcs.jj_colocate", "Colocated Jujutsu (jj) + Git", "VCS",
         "Modern change-based VCS coexisting directly with a Git repository.",
         "Use Git Studio -> Init jj to colocate. Every edit is tracked automatically with undoable operation logs.",
         "jj git init --colocate\njj describe -m \"feat: ...\"\njj undo\n", ""},
        {"vcs.worktrees", "Parallel Agent Workspaces", "VCS",
         "Isolated working copies for feature work, bugfixes, and AI agents.",
         "Create isolated workspaces inside Git Studio -> Spaces so agents never trample your main tree.",
         "jj workspace add --name agent-fix ../agent-fix\n", ""},
        // IDE & Extensions
        {"ide.palette", "Unified Palette (Ctrl+P / Ctrl+Shift+P)", "IDE",
         "Single fuzzy-ranked launcher for files, commands, symbols, and extensions.",
         "Prefixes: plain text (all), '>' (commands & extensions), '@' (active file symbols), ':123' (go to line).",
         "Ctrl+P        -> Quick Open (All / Files)\nCtrl+Shift+P  -> Commands mode (>)\n", ""},
        {"ide.contract", "Extension Architecture (Foundry / Resolve / Pulse)", "IDE",
         "Every extension plugs into 4 core subsystems.",
         "1. Foundry (ExtensionManager manifest)\n2. Resolve (petgraph + resolvo conflict/cycle check)\n3. OperationCoordinator (bounded resource leases)\n4. Pulse (structured EventHub events + deep-link actions).",
         "extensions/<ext-id>/manifest.json\n", ""},
        {"ide.wal", "WAL Atomic Saves & Preservation", "IDE",
         "Crash-safe writes via write-temp -> fsync -> shadow backup -> atomic rename.",
         "All mutable extension configs, Search & Replace edits, and reverts store recovery snapshots under .zerodeaths/history/.",
         "", ""},
        {"ide.debug", "Debugging with lldb-dap", "IDE",
         "Integrated breakpoint gutter, call stack, locals, watch expressions, and REPL.",
         "F5 starts/continues debugging, F9 toggles breakpoints, F10/F11/Shift+F11 step, Ctrl+F5 runs without debugger.",
         "", ""},
        {"ide.ai_sidecar", "zd-ai Sidecar (ACP v1 + MCP)", "IDE",
         "Pure-permissive Rust AI companion speaking ACP stdio and rmcp MCP.",
         "Supports multi-turn chat, approval-gated write_file, local Ollama/llama.cpp, and cloud OpenAI/Anthropic/Gemini.",
         "", ""},
        // TUI
        {"tui.ir_apps", "Built-in TUI Terminal & ir Commands", "TUI",
         "VT/xterm alternate-screen terminal with full keyboard forwarding.",
         "Launch ir pmon, ir nettop, ir fm, ir gitv, ir sysinfo, ir edit, or ir hexview directly from Terminal or Palette.",
         "Ctrl+` to toggle terminal drawer; click TUI Mode for full key capture.\n", ""},
    };
}

void DocsBrowser::indexWorkspaceDocs(const std::filesystem::path& workspaceRoot,
                                     zd::resolver::OperationCoordinator& coordinator,
                                     zd::events::EventHub* pulse) {
    if (workspaceRoot.empty()) return;
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return;

    // Remove previously indexed workspace docs before re-indexing
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                  [](const DocEntry& e) { return !e.sourceFile.empty(); }),
                   entries_.end());

    static const char* kDocFiles[] = {
        "README.md", "ROADMAP.md", "NOTICE", "THIRD_PARTY_NOTICES.md", "plugins/README.md"
    };
    std::error_code ec;
    int added = 0;
    for (const char* rel : kDocFiles) {
        const auto full = workspaceRoot / rel;
        if (!std::filesystem::is_regular_file(full, ec)) continue;
        DocEntry d;
        d.id = std::string("ws.") + rel;
        d.title = rel;
        d.category = "Docs";
        d.summary = "Workspace documentation file";
        d.body = readSnippetFile(full, 12288);
        d.sourceFile = full.string();
        entries_.push_back(std::move(d));
        ++added;
    }
    coordinator.release(lease);

    if (pulse && added > 0) {
        zd::events::PulseEvent ev;
        ev.source = "ext.docs_browser";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "DOCS_INDEXED";
        ev.title = "Indexed " + std::to_string(added) + " workspace doc file(s)";
        ev.dedupKey = "ext.docs_browser.index";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

std::vector<DocEntry> DocsBrowser::search(const std::string& query, const std::string& category) const {
    const std::string q = toLower(query);
    const std::string cat = toLower(category);
    std::vector<DocEntry> out;
    for (const auto& e : entries_) {
        if (!cat.empty() && cat != "all" && toLower(e.category) != cat) continue;
        if (!q.empty()) {
            const std::string hay = toLower(e.title + " " + e.category + " " + e.summary + " " + e.body);
            if (hay.find(q) == std::string::npos) continue;
        }
        out.push_back(e);
    }
    return out;
}

} // namespace zd::extensions
