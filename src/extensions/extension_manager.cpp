// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/extension_manager.hpp"

#include "json.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>
#include <thread>
#include <unordered_map>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace zd::extensions {

namespace {

using json = nlohmann::json;

bool parseKindStrict(const std::string& k, ExtensionKind& out) {
    if (k == "ide" || k == "feature") { out = ExtensionKind::IdeFeature; return true; }
    if (k == "compiler") { out = ExtensionKind::CompilerToolchain; return true; }
    if (k == "sdk") { out = ExtensionKind::Sdk; return true; }
    if (k == "build") { out = ExtensionKind::BuildProvider; return true; }
    if (k == "lsp") { out = ExtensionKind::LanguageService; return true; }
    if (k == "debugger") { out = ExtensionKind::Debugger; return true; }
    if (k == "analyzer") { out = ExtensionKind::Analyzer; return true; }
    if (k == "ai") { out = ExtensionKind::AiProvider; return true; }
    if (k == "tool") { out = ExtensionKind::ToolIntegration; return true; }
    return false;
}

bool isValidManifestId(const std::string& id) {
    if (id.empty() || id.size() > 128) return false;
    for (char ch : id) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (!(std::isalnum(c) || ch == '.' || ch == '_' || ch == '-')) return false;
    }
    return true;
}

std::string toLowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string runResolveCli(const std::filesystem::path& exe, const std::string& stdinJson) {
#ifdef _WIN32
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE outRead = nullptr, outWrite = nullptr;
    HANDLE inRead = nullptr, inWrite = nullptr;
    if (!CreatePipe(&outRead, &outWrite, &sa, 0) || !CreatePipe(&inRead, &inWrite, &sa, 0)) {
        if (outRead) CloseHandle(outRead);
        if (outWrite) CloseHandle(outWrite);
        if (inRead) CloseHandle(inRead);
        if (inWrite) CloseHandle(inWrite);
        return {};
    }
    SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = inRead;
    si.hStdOutput = outWrite;
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);

    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"\"" + exe.wstring() + L"\"";
    const BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(outWrite);
    CloseHandle(inRead);
    if (!ok) {
        CloseHandle(outRead);
        CloseHandle(inWrite);
        return {};
    }

    // Feed stdin from a helper thread so large manifest sets cannot deadlock the
    // pipe while the main thread waits for zd-resolve's stdout.
    std::thread writer([inWrite, &stdinJson]() {
        const char* data = stdinJson.data();
        std::size_t remaining = stdinJson.size();
        while (remaining > 0) {
            const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(remaining, 64 * 1024));
            DWORD written = 0;
            if (!WriteFile(inWrite, data, chunk, &written, nullptr) || written == 0) break;
            data += written;
            remaining -= written;
        }
        CloseHandle(inWrite);
    });

    std::string out;
    char buf[4096];
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    while (std::chrono::steady_clock::now() < deadline) {
        DWORD avail = 0;
        if (!PeekNamedPipe(outRead, nullptr, 0, nullptr, &avail, nullptr)) {
            break;
        }
        if (avail > 0) {
            DWORD n = 0;
            const DWORD toRead = std::min<DWORD>(avail, static_cast<DWORD>(sizeof(buf)));
            if (!ReadFile(outRead, buf, toRead, &n, nullptr) || n == 0) break;
            out.append(buf, n);
            continue;
        }
        if (WaitForSingleObject(pi.hProcess, 15) == WAIT_OBJECT_0) {
            // Drain any remaining output
            while (PeekNamedPipe(outRead, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
                DWORD n = 0;
                const DWORD toRead = std::min<DWORD>(avail, static_cast<DWORD>(sizeof(buf)));
                if (!ReadFile(outRead, buf, toRead, &n, nullptr) || n == 0) break;
                out.append(buf, n);
            }
            break;
        }
    }
    if (WaitForSingleObject(pi.hProcess, 0) != WAIT_OBJECT_0) {
        TerminateProcess(pi.hProcess, 1);
    }
    writer.join();
    CloseHandle(outRead);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return out;
#else
    (void)exe;
    (void)stdinJson;
    return {};
#endif
}

} // namespace

const char* extensionKindLabel(ExtensionKind kind) {
    switch (kind) {
    case ExtensionKind::IdeFeature: return "ide";
    case ExtensionKind::CompilerToolchain: return "compiler";
    case ExtensionKind::Sdk: return "sdk";
    case ExtensionKind::BuildProvider: return "build";
    case ExtensionKind::LanguageService: return "lsp";
    case ExtensionKind::Debugger: return "debugger";
    case ExtensionKind::Analyzer: return "analyzer";
    case ExtensionKind::AiProvider: return "ai";
    case ExtensionKind::ToolIntegration: return "tool";
    }
    return "ide";
}

const char* lifecycleStateLabel(LifecycleState state) {
    switch (state) {
    case LifecycleState::Discovered: return "discovered";
    case LifecycleState::Enabled: return "enabled";
    case LifecycleState::Disabled: return "disabled";
    case LifecycleState::BlockedByConflict: return "conflict";
    case LifecycleState::Failed: return "failed";
    }
    return "discovered";
}

bool ResolutionPlan::fromJson(const std::string& jsonText, ResolutionPlan& out) {
    try {
        json doc = json::parse(jsonText, nullptr, false);
        if (doc.is_discarded() || !doc.is_object()) return false;

        auto readStr = [](const json& obj, const char* key, std::string& dst) -> bool {
            const auto it = obj.find(key);
            if (it == obj.end() || it->is_null()) return true;
            if (!it->is_string()) return false;
            dst = it->get<std::string>();
            return true;
        };
        auto readBool = [](const json& obj, const char* key, bool& dst) -> bool {
            const auto it = obj.find(key);
            if (it == obj.end() || it->is_null()) return true;
            if (!it->is_boolean()) return false;
            dst = it->get<bool>();
            return true;
        };
        auto readStringArray = [&](const json& obj, const char* key,
                                   std::vector<std::string>& dst) -> bool {
            dst.clear();
            const auto it = obj.find(key);
            if (it == obj.end() || it->is_null()) return true;
            if (!it->is_array()) return false;
            for (const auto& s : *it) {
                if (!s.is_string()) return false;
                dst.push_back(s.get<std::string>());
            }
            return true;
        };

        ResolutionPlan p;
        p.planId = "plan-local";
        p.valid = true;
        if (!readStr(doc, "plan_id", p.planId)) return false;
        if (!readBool(doc, "valid", p.valid)) return false;
        if (!readStr(doc, "summary", p.rawSummary)) return false;
        if (!readStringArray(doc, "activation_order", p.activationOrder)) return false;

        const auto cyclesIt = doc.find("cycles");
        if (cyclesIt != doc.end() && !cyclesIt->is_null()) {
            if (!cyclesIt->is_array()) return false;
            for (const auto& cyc : *cyclesIt) {
                if (!cyc.is_array()) return false;
                std::vector<std::string> path;
                for (const auto& s : cyc) {
                    if (!s.is_string()) return false;
                    path.push_back(s.get<std::string>());
                }
                if (!path.empty()) p.cycles.push_back(std::move(path));
            }
        }

        const auto conflictsIt = doc.find("conflicts");
        if (conflictsIt != doc.end() && !conflictsIt->is_null()) {
            if (!conflictsIt->is_array()) return false;
            for (const auto& c : *conflictsIt) {
                if (!c.is_object()) return false;
                ConflictItem ci;
                ci.kind = "conflict";
                ci.severity = "error";
                if (!readStr(c, "kind", ci.kind) || !readStr(c, "severity", ci.severity) ||
                    !readStr(c, "summary", ci.summary) ||
                    !readStringArray(c, "involved_ids", ci.involvedIds) ||
                    !readStringArray(c, "suggested_actions", ci.suggestedActions)) {
                    return false;
                }
                p.conflicts.push_back(std::move(ci));
            }
        }

        const auto nodesIt = doc.find("nodes");
        if (nodesIt != doc.end() && !nodesIt->is_null()) {
            if (!nodesIt->is_array()) return false;
            for (const auto& n : *nodesIt) {
                if (!n.is_object()) return false;
                GraphNode gn;
                gn.kind = "extension";
                gn.hasConflict = false;
                if (!readStr(n, "id", gn.id) || !readStr(n, "kind", gn.kind) ||
                    !readBool(n, "has_conflict", gn.hasConflict)) {
                    return false;
                }
                p.nodes.push_back(std::move(gn));
            }
        }

        const auto edgesIt = doc.find("edges");
        if (edgesIt != doc.end() && !edgesIt->is_null()) {
            if (!edgesIt->is_array()) return false;
            for (const auto& e : *edgesIt) {
                if (!e.is_object()) return false;
                GraphEdge ge;
                if (!readStr(e, "from", ge.from) || !readStr(e, "to", ge.to) ||
                    !readStr(e, "label", ge.label) || !readBool(e, "conflict", ge.conflict)) {
                    return false;
                }
                p.edges.push_back(std::move(ge));
            }
        }

        out = std::move(p);
        return true;
    } catch (...) {
        return false;
    }
}

void ExtensionManager::registerBuiltinManifests() {
    upsertManifest({
        "zd.build.cmake", "CMake + Ninja Provider", "1.0.0", ExtensionKind::BuildProvider,
        {"project.read", "build.targets.read", "process.launch:cmake"},
        {}, {{"cmake", ""}}, {}, {}, {"build.provider.cmake"}, {"cmake_configure"}, {}, 80, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.lsp.clangd", "clangd Language Service", "1.0.0", ExtensionKind::LanguageService,
        {"lsp.client", "diagnostics.publish"},
        {{"zd.build.cmake", "", true, false}}, {{"clang", "", true, false}}, {}, {}, {"lsp.cpp"}, {}, {}, 75, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.debug.lldb", "lldb-dap Debugger", "1.0.0", ExtensionKind::Debugger,
        {"dap.client", "process.launch:lldb-dap"},
        {{"zd.build.cmake", "", true, false}}, {}, {}, {}, {"debugger.cpp"}, {}, {}, 70, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.vcs.jj", "Jujutsu + Git Workspace Studio", "1.0.0", ExtensionKind::IdeFeature,
        {"vcs.workspace", "diff.review"},
        {}, {}, {}, {}, {"vcs.studio"}, {}, {}, 65, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.ai.sidecar", "zd-ai ACP/MCP Companion", "0.1.0", ExtensionKind::AiProvider,
        {"acp.agent", "mcp.server", "workspace.read"},
        {{"zd.vcs.jj", "", true, false}}, {}, {}, {}, {"ai.agent"}, {}, {}, 60, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.ai.missions", "Autonomous Agent Worktree Mission Runner", "1.0.0", ExtensionKind::AiProvider,
        {"ai.agent", "workspace.worktree", "build.run", "test.run", "workspace.write"},
        {{"zd.vcs.jj", "", true, true}, {"zd.build.cmake", "", true, true}, {"zd.ai.chat", "", true, true}},
        {}, {}, {}, {"ai.missions", "ai.worktree_runner"}, {"missions_panel"}, {}, 58, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.ui.arch_map", "Interactive Architecture & Runtime Map", "1.0.0", ExtensionKind::IdeFeature,
        {"ui.canvas", "workspace.read", "scip.read", "debug.read", "workspace.write"},
        {{"zd.build.graph", "", true, true}, {"zd.ui.dep_matrix", "", true, true}, {"zd.ui.git_heatmap", "", true, true}},
        {}, {}, {}, {"ui.arch_map", "intel.spatial_graph"}, {"arch_map_canvas"}, {}, 62, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.debug.mem_regs", "Interactive Memory & Register Inspector", "1.0.0", ExtensionKind::Debugger,
        {"debug.read", "memory.inspect", "workspace.write"},
        {{"zd.debug.lldb", "", true, true}},
        {}, {}, {}, {"debug.memory", "debug.registers"}, {"mem_regs_panel"}, {}, 64, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.quality.fault_timeline", "Fault Timeline & Self-Heal Fixer", "1.0.0", ExtensionKind::Analyzer,
        {"diagnostics.read", "ai.missions.launch", "workspace.write"},
        {{"zd.ai.missions", "", true, true}},
        {}, {}, {}, {"quality.fault_timeline", "debug.crash_classifier"}, {"fault_timeline_panel"}, {}, 59, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.cpp.build_opt", "C++ Header Optimizer & PCH/Unity Studio", "1.0.0", ExtensionKind::Analyzer,
        {"workspace.read", "cpp.analyze", "workspace.write"},
        {{"zd.build.cmake", "", true, true}, {"zd.cpp.includes", "", true, true}},
        {}, {}, {}, {"cpp.pch_optimizer", "cpp.unity_advisor"}, {"build_opt_panel"}, {}, 57, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.tasks.pipelines", "Multi-Step Automation Pipelines", "1.0.0", ExtensionKind::ToolIntegration,
        {"process.launch", "workspace.read", "workspace.write"},
        {{"zd.tasks.runner", "", true, true}},
        {}, {}, {}, {"tasks.pipelines"}, {"pipelines_panel"}, {}, 55, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.db.sqlite_browser", "SQLite & Local Database Browser", "1.0.0", ExtensionKind::ToolIntegration,
        {"workspace.read", "db.inspect", "workspace.write"},
        {}, {}, {}, {}, {"db.sqlite", "db.query_runner"}, {"sqlite_browser_panel"}, {}, 54, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.net.socket_monitor", "Local Network, Port & Socket Monitor", "1.0.0", ExtensionKind::ToolIntegration,
        {"net.inspect", "process.read", "workspace.write"},
        {}, {}, {}, {}, {"net.socket_monitor", "net.port_scanner"}, {"socket_monitor_panel"}, {}, 53, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.vcs.diff_history", "Git/JJ File History & Commit Diff", "1.0.0", ExtensionKind::IdeFeature,
        {"vcs.read", "diff.review", "workspace.write"},
        {{"zd.vcs.jj", "", true, true}},
        {}, {}, {}, {"vcs.file_history", "vcs.commit_compare"}, {"diff_history_panel"}, {}, 61, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.ui.shader_preview", "Shader Lab (GLSL/HLSL Preview & Validator)", "1.0.0", ExtensionKind::IdeFeature,
        {"ui.canvas", "workspace.read", "shader.validate", "workspace.write"},
        {}, {}, {}, {}, {"ui.shader_lab", "shader.validator"}, {"shader_preview_panel"}, {}, 58, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.ui.struct_layout", "C/C++ Struct Padding & Memory Layout Visualizer", "1.0.0", ExtensionKind::Analyzer,
        {"ui.canvas", "cpp.analyze", "workspace.read"},
        {{"zd.cpp.includes", "", true, true}},
        {}, {}, {}, {"ui.struct_layout", "cpp.padding_analyzer"}, {"struct_layout_panel"}, {}, 56, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.ui.profiler_flame", "Trace & Flamegraph Viewer", "1.0.0", ExtensionKind::Analyzer,
        {"ui.canvas", "perf.trace", "workspace.read", "workspace.write"},
        {}, {}, {}, {}, {"ui.flamegraph", "perf.trace_viewer"}, {"profiler_flame_panel"}, {}, 60, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.cpp.static_analysis", "Clang-Tidy / cppcheck / Clang Static Analyzer Studio", "1.0.0", ExtensionKind::Analyzer,
        {"cpp.analyze", "workspace.read", "workspace.write", "process.spawn", "diagnostics.publish", "ui.canvas"},
        {{"zd.build.cmake", "", true, true}, {"zd.lsp.clangd", "", true, true}},
        {}, {}, {}, {"cpp.static_analysis", "cpp.fix_preview"}, {"static_analysis_panel"}, {}, 63, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.test.coverage", "Coverage Runner & Diff Coverage", "1.0.0", ExtensionKind::Analyzer,
        {"test.coverage", "workspace.read", "workspace.write", "process.spawn", "diagnostics.publish", "ui.canvas"},
        {{"zd.test.adapters", "", true, true}, {"zd.build.cmake", "", true, true}},
        {}, {}, {}, {"test.coverage", "test.diff_coverage"}, {"coverage_panel"}, {}, 61, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.cpp.abi_guard", "ABI & Public API Compatibility Checker", "1.0.0", ExtensionKind::Analyzer,
        {"cpp.analyze", "workspace.read", "workspace.write", "diagnostics.publish", "ui.canvas"},
        {{"zd.ui.struct_layout", "", true, true}, {"zd.debug.symbols", "", true, true}},
        {}, {}, {}, {"cpp.abi_guard", "cpp.abi_baseline"}, {"abi_guard_panel"}, {}, 62, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.cpp.preprocessor", "Preprocessor & Macro Expansion Explorer", "1.0.0", ExtensionKind::Analyzer,
        {"cpp.analyze", "workspace.read", "process.spawn", "diagnostics.publish", "ui.canvas"},
        {{"zd.lsp.clangd", "", true, true}, {"zd.build.cmake", "", true, true}},
        {}, {}, {}, {"cpp.preprocessor", "cpp.macro_expansion"}, {"preprocessor_panel"}, {}, 59, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.cpp.fuzz_lab", "LibFuzzer/AFL Harness & Corpus Manager", "1.0.0", ExtensionKind::ToolIntegration,
        {"workspace.read", "workspace.write", "process.spawn", "diagnostics.publish", "ui.canvas"},
        {{"zd.test.adapters", "", true, true}},
        {}, {}, {}, {"cpp.fuzz_lab", "cpp.fuzz_harness"}, {"fuzz_lab_panel"}, {}, 58, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.ui.merge_resolver", "Three-Way Merge Conflict Center", "1.0.0", ExtensionKind::IdeFeature,
        {"workspace.read", "workspace.write", "process.spawn", "diagnostics.publish", "ui.canvas"},
        {{"zd.vcs.diff_history", "", true, true}},
        {}, {}, {}, {"ui.merge_resolver", "ui.merge_conflict_resolution"}, {"merge_resolver_panel"}, {}, 57, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.ui.build_matrix", "Build & Toolchain Matrix Dashboard", "1.0.0", ExtensionKind::IdeFeature,
        {"workspace.read", "workspace.write", "process.spawn", "diagnostics.publish", "ui.canvas"},
        {{"zd.tasks.runner", "", true, true}, {"zd.build.cmake", "", true, true}},
        {}, {}, {}, {"ui.build_matrix", "build.matrix_dashboard"}, {"build_matrix_panel"}, {}, 56, LifecycleState::Enabled
    });
    upsertManifest({
        "zd.quality.triage", "Diagnostic Bundle & Triage", "1.0.0", ExtensionKind::IdeFeature,
        {"workspace.read", "workspace.write", "process.spawn", "diagnostics.publish", "ui.canvas"},
        {{"zd.debug.crashdump", "", true, true}},
        {}, {}, {}, {"quality.triage", "quality.diagnostic_bundle"}, {"triage_panel"}, {}, 55, LifecycleState::Enabled
    });
}

void ExtensionManager::upsertManifest(ExtensionManifest manifest) {
    for (auto& m : manifests_) {
        if (m.id == manifest.id) {
            m = std::move(manifest);
            return;
        }
    }
    manifests_.push_back(std::move(manifest));
}

bool ExtensionManager::setEnabled(const std::string& id, bool enabled) {
    for (auto& m : manifests_) {
        if (m.id == id) {
            m.state = enabled ? LifecycleState::Enabled : LifecycleState::Disabled;
            return true;
        }
    }
    return false;
}

bool ExtensionManager::parseManifestJson(const std::string& jsonText, ExtensionManifest& out,
                                         std::string* errorOut) {
    auto fail = [&](const std::string& msg) {
        if (errorOut) *errorOut = msg;
        return false;
    };
    json doc = json::parse(jsonText, nullptr, false);
    if (doc.is_discarded()) return fail("Malformed JSON in manifest");
    if (!doc.is_object()) return fail("Manifest root must be a JSON object");

    ExtensionManifest m;
    const auto idIt = doc.find("id");
    if (idIt == doc.end() || !idIt->is_string()) return fail("Manifest 'id' must be a string");
    m.id = idIt->get<std::string>();
    if (!isValidManifestId(m.id)) return fail("Manifest 'id' is empty or contains invalid characters");

    if (const auto it = doc.find("displayName"); it != doc.end()) {
        if (!it->is_string()) return fail("Manifest 'displayName' must be a string");
        m.displayName = it->get<std::string>();
    }
    if (m.displayName.empty()) m.displayName = m.id;

    if (const auto it = doc.find("version"); it != doc.end()) {
        if (!it->is_string() || it->get<std::string>().empty()) {
            return fail("Manifest 'version' must be a non-empty string");
        }
        m.version = it->get<std::string>();
    }
    if (const auto it = doc.find("kind"); it != doc.end()) {
        if (!it->is_string()) return fail("Manifest 'kind' must be a string");
        const std::string kindStr = it->get<std::string>();
        if (!parseKindStrict(kindStr, m.kind)) {
            return fail("Unknown manifest kind '" + kindStr + "'");
        }
    }
    if (const auto it = doc.find("priority"); it != doc.end()) {
        if (!it->is_number_integer()) return fail("Manifest 'priority' must be an integer");
        m.priority = it->get<int>();
        if (m.priority < -10000 || m.priority > 10000) {
            return fail("Manifest 'priority' is out of range");
        }
    }
    m.state = LifecycleState::Enabled;

    auto readStrings = [&](const char* key, std::vector<std::string>& dst) -> bool {
        dst.clear();
        const auto it = doc.find(key);
        if (it == doc.end() || it->is_null()) return true;
        if (!it->is_array()) {
            if (errorOut) *errorOut = std::string("Manifest '") + key + "' must be an array of strings";
            return false;
        }
        for (const auto& v : *it) {
            if (!v.is_string()) {
                if (errorOut) *errorOut = std::string("Manifest '") + key + "' entries must be strings";
                return false;
            }
            dst.push_back(v.get<std::string>());
        }
        return true;
    };
    auto readReqs = [&](const char* key, std::vector<ExtensionRequirement>& dst) -> bool {
        dst.clear();
        const auto it = doc.find(key);
        if (it == doc.end() || it->is_null()) return true;
        if (!it->is_array()) {
            if (errorOut) *errorOut = std::string("Manifest '") + key + "' must be an array";
            return false;
        }
        for (const auto& v : *it) {
            if (v.is_string()) {
                const auto s = v.get<std::string>();
                if (s.empty()) {
                    if (errorOut) *errorOut = std::string("Manifest '") + key + "' contains an empty requirement";
                    return false;
                }
                dst.push_back({s, "", false, false});
            } else if (v.is_object()) {
                ExtensionRequirement req;
                const auto rid = v.find("id");
                if (rid == v.end() || !rid->is_string() || rid->get<std::string>().empty()) {
                    if (errorOut) *errorOut = std::string("Manifest '") + key + "' requirement missing string 'id'";
                    return false;
                }
                req.id = rid->get<std::string>();
                if (const auto c = v.find("constraint"); c != v.end()) {
                    if (!c->is_string()) {
                        if (errorOut) *errorOut = std::string("Manifest '") + key + "' constraint must be a string";
                        return false;
                    }
                    req.constraint = c->get<std::string>();
                }
                if (const auto o = v.find("optional"); o != v.end()) {
                    if (!o->is_boolean()) {
                        if (errorOut) *errorOut = std::string("Manifest '") + key + "' optional must be a boolean";
                        return false;
                    }
                    req.optional = o->get<bool>();
                }
                if (const auto d = v.find("deferred"); d != v.end()) {
                    if (!d->is_boolean()) {
                        if (errorOut) *errorOut = std::string("Manifest '") + key + "' deferred must be a boolean";
                        return false;
                    }
                    req.deferred = d->get<bool>();
                }
                dst.push_back(std::move(req));
            } else {
                if (errorOut) *errorOut = std::string("Manifest '") + key + "' entries must be strings or objects";
                return false;
            }
        }
        return true;
    };

    if (!readStrings("capabilities", m.capabilities)) return false;
    if (!readStrings("conflictsWith", m.conflictsWith)) return false;
    if (!readStrings("provides", m.provides)) return false;
    if (!readStrings("ownsTargets", m.ownsTargets)) return false;
    if (!readStrings("ownsFiles", m.ownsFiles)) return false;
    if (!readReqs("requiresExtensions", m.requiresExtensions)) return false;
    if (!readReqs("requiresCompilers", m.requiresCompilers)) return false;
    if (!readReqs("requiresSdks", m.requiresSdks)) return false;
    out = std::move(m);
    return true;
}

std::size_t ExtensionManager::scanExtensionsDir(const std::filesystem::path& dir) {
    std::error_code ec;
    if (dir.empty() || !std::filesystem::is_directory(dir, ec)) return 0;
    std::vector<std::filesystem::path> subdirs;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (ec) break;
        if (entry.is_directory(ec)) subdirs.push_back(entry.path());
    }
    if (ec) {
        scanIssues_.push_back({"EXTENSION_DIR_UNREADABLE", "warning", dir,
                               "Could not read extensions directory: " + ec.message()});
        return 0;
    }
    std::sort(subdirs.begin(), subdirs.end());

    std::size_t loaded = 0;
    std::set<std::string> seenIds;
    constexpr std::uintmax_t kMaxManifestBytes = 256 * 1024;
    for (const auto& sub : subdirs) {
        const auto mf = sub / "manifest.json";
        std::error_code statEc;
        if (!std::filesystem::is_regular_file(mf, statEc)) {
            scanIssues_.push_back({"EXTENSION_MANIFEST_MISSING", "warning", sub,
                                   "Extension folder '" + sub.filename().string() + "' has no manifest.json"});
            continue;
        }
        const auto sz = std::filesystem::file_size(mf, statEc);
        if (statEc) {
            scanIssues_.push_back({"EXTENSION_MANIFEST_UNREADABLE", "warning", mf,
                                   "Could not stat manifest: " + statEc.message()});
            continue;
        }
        if (sz > kMaxManifestBytes) {
            scanIssues_.push_back({"EXTENSION_MANIFEST_TOO_LARGE", "error", mf,
                                   "Manifest exceeds 256 KiB (" + std::to_string(sz) + " bytes)"});
            continue;
        }
        std::ifstream in(mf, std::ios::binary);
        if (!in) {
            scanIssues_.push_back({"EXTENSION_MANIFEST_UNREADABLE", "warning", mf,
                                   "Could not open manifest for reading"});
            continue;
        }
        std::ostringstream ss;
        ss << in.rdbuf();
        ExtensionManifest m;
        std::string parseErr;
        if (!parseManifestJson(ss.str(), m, &parseErr)) {
            scanIssues_.push_back({"EXTENSION_MANIFEST_INVALID", "error", mf, parseErr});
            continue;
        }
        if (!seenIds.insert(m.id).second) {
            scanIssues_.push_back({"EXTENSION_DUPLICATE_ID", "warning", mf,
                                   "Duplicate extension id '" + m.id + "' ignored"});
            continue;
        }
        upsertManifest(std::move(m));
        ++loaded;
    }
    return loaded;
}

std::string ExtensionManager::buildResolverRequestJson(
    const zd::toolchains::ToolchainInventory& inventory) const {
    auto dumpReqs = [](const std::vector<ExtensionRequirement>& reqs) {
        json arr = json::array();
        for (const auto& r : reqs) {
            arr.push_back({
                {"id", r.id},
                {"constraint", r.constraint},
                {"optional", r.optional},
                {"deferred", r.deferred},
            });
        }
        return arr;
    };

    json exts = json::array();
    for (const auto& m : manifests_) {
        if (m.state == LifecycleState::Disabled) continue;
        exts.push_back({
            {"id", m.id},
            {"version", m.version},
            {"priority", m.priority},
            {"requires_extensions", dumpReqs(m.requiresExtensions)},
            {"requires_compilers", dumpReqs(m.requiresCompilers)},
            {"requires_sdks", dumpReqs(m.requiresSdks)},
            {"conflicts_with", m.conflictsWith},
            {"provides", m.provides},
            {"owns_targets", m.ownsTargets},
            {"owns_files", m.ownsFiles},
        });
    }

    json tcs = json::array();
    for (const auto& t : inventory.toolchains()) {
        tcs.push_back({
            {"id", t.id},
            {"family", t.compilerFamily},
            {"version", t.version},
            {"sdk_name", t.sdkName},
            {"sdk_version", t.sdkVersion},
            {"complete", t.complete},
        });
    }

    return json{{"extensions", exts}, {"toolchains", tcs}}.dump();
}

ResolutionPlan ExtensionManager::analyzeConflicts(
    const zd::toolchains::ToolchainInventory& inventory,
    const std::filesystem::path& zdResolveExe) const {
    std::error_code ec;
    if (!zdResolveExe.empty() && std::filesystem::is_regular_file(zdResolveExe, ec)) {
        const std::string req = buildResolverRequestJson(inventory);
        const std::string raw = runResolveCli(zdResolveExe, req);
        ResolutionPlan plan;
        if (ResolutionPlan::fromJson(raw, plan)) {
            return plan;
        }
    }

    // Deterministic in-process fallback if zd-resolve binary is absent or failed.
    ResolutionPlan plan;
    plan.planId = "plan-fallback";

    std::vector<const ExtensionManifest*> active;
    std::unordered_map<std::string, const ExtensionManifest*> byId;
    std::set<std::string> activeIds;
    for (const auto& m : manifests_) {
        if (m.state == LifecycleState::Disabled) continue;
        active.push_back(&m);
        if (byId.find(m.id) == byId.end()) byId[m.id] = &m;
        activeIds.insert(m.id);
    }

    std::unordered_map<std::string, std::string> targetOwner;
    std::unordered_map<std::string, std::string> fileOwner;
    std::set<std::string> conflictNodeIds;
    std::unordered_map<std::string, std::vector<std::string>> hardAdj;

    auto addConflict = [&](const std::string& kind, const std::string& severity,
                           const std::string& summary, std::vector<std::string> ids,
                           std::vector<std::string> actions) {
        if (severity == "error") plan.valid = false;
        for (const auto& id : ids) conflictNodeIds.insert(id);
        plan.conflicts.push_back({kind, severity, summary, std::move(ids), std::move(actions)});
    };

    for (const auto* mp : active) {
        const auto& m = *mp;
        plan.nodes.push_back({m.id, "extension", false});
        for (const auto& t : m.ownsTargets) {
            if (auto it = targetOwner.find(t); it != targetOwner.end()) {
                addConflict("target_overlap", "error",
                            "Duplicate target '" + t + "' claimed by " + it->second + " and " + m.id,
                            {it->second, m.id},
                            {"Keep higher priority provider", "Disable one extension",
                             "Isolate into separate profiles"});
                plan.edges.push_back({it->second, "target:" + t, "owns", true});
                plan.edges.push_back({m.id, "target:" + t, "owns", true});
            } else {
                targetOwner[t] = m.id;
                plan.edges.push_back({m.id, "target:" + t, "owns", false});
            }
        }
        for (const auto& f : m.ownsFiles) {
            if (auto it = fileOwner.find(f); it != fileOwner.end()) {
                addConflict("file_collision", "error",
                            "File ownership collision on '" + f + "' between " + it->second + " and " + m.id,
                            {it->second, m.id},
                            {"Isolate both environments", "Expose via named toolchain profiles"});
            } else {
                fileOwner[f] = m.id;
            }
        }
    }

    // Dependency existence, version constraints, self cycles, and mutual exclusions
    std::set<std::pair<std::string, std::string>> seenMutex;
    for (const auto* mp : active) {
        const auto& m = *mp;
        for (const auto& req : m.requiresExtensions) {
            if (req.id.empty()) continue;
            if (req.id == m.id && !req.deferred) {
                addConflict("cycle", "error",
                            "Hard initialization cycle: " + m.id + " -> " + m.id,
                            {m.id},
                            {"Mark the self-dependency as 'deferred' or remove it",
                             "Disable '" + m.id + "'"});
                plan.cycles.push_back({m.id});
                plan.edges.push_back({m.id, m.id, "requires", true});
                continue;
            }
            auto dit = byId.find(req.id);
            if (dit == byId.end()) {
                if (!req.optional) {
                    addConflict("missing_dep", "error",
                                m.id + " requires missing extension '" + req.id + "'",
                                {m.id, req.id},
                                {"Install '" + req.id + "'", "Disable '" + m.id + "'"});
                    plan.edges.push_back({m.id, req.id, "missing", true});
                    plan.nodes.push_back({req.id, "extension", true});
                }
                continue;
            }
            const auto& target = *dit->second;
            if (!req.constraint.empty() &&
                !zd::toolchains::ToolchainInventory::satisfiesVersionConstraint(target.version, req.constraint)) {
                addConflict("version_mismatch", "error",
                            m.id + " requires " + req.id + " " + req.constraint +
                                " (found version '" + target.version + "')",
                            {m.id, req.id},
                            {"Update '" + req.id + "' to a matching version",
                             "Relax the constraint in '" + m.id + "'"});
                plan.edges.push_back({m.id, req.id, "requires " + req.constraint, true});
                continue;
            }
            plan.edges.push_back({m.id, req.id, req.deferred ? "deferred" : "requires", false});
            if (!req.deferred) hardAdj[req.id].push_back(m.id);
        }
        for (const auto& other : m.conflictsWith) {
            if (other.empty() || other == m.id || !activeIds.count(other)) continue;
            auto pair = (m.id < other) ? std::make_pair(m.id, other) : std::make_pair(other, m.id);
            if (!seenMutex.insert(pair).second) continue;
            addConflict("mutual_exclusion", "error",
                        "'" + m.id + "' and '" + other + "' are mutually exclusive",
                        {m.id, other},
                        {"Keep '" + m.id + "'", "Keep '" + other + "'",
                         "Isolate into separate profiles"});
            plan.edges.push_back({m.id, other, "conflicts", true});
        }
    }

    // Cycle detection over non-deferred hard dependency edges
    {
        std::unordered_map<std::string, int> color; // 0=unvisited, 1=visiting, 2=done
        std::vector<std::string> stack;
        std::set<std::string> reportedCycles;
        std::function<void(const std::string&)> dfs = [&](const std::string& u) {
            color[u] = 1;
            stack.push_back(u);
            auto adjIt = hardAdj.find(u);
            if (adjIt != hardAdj.end()) {
                // Deterministic traversal; skip self edges already reported above.
                auto nexts = adjIt->second;
                std::sort(nexts.begin(), nexts.end());
                nexts.erase(std::unique(nexts.begin(), nexts.end()), nexts.end());
                for (const auto& v : nexts) {
                    if (v == u) continue;
                    if (color[v] == 0) {
                        dfs(v);
                    } else if (color[v] == 1) {
                        auto pos = std::find(stack.begin(), stack.end(), v);
                        if (pos == stack.end()) continue;
                        std::vector<std::string> cycle(pos, stack.end());
                        auto sortedCycle = cycle;
                        std::sort(sortedCycle.begin(), sortedCycle.end());
                        std::string key;
                        for (const auto& id : sortedCycle) key += id + "|";
                        if (reportedCycles.insert(key).second) {
                            plan.cycles.push_back(sortedCycle);
                            std::string display;
                            for (const auto& id : cycle) display += id + " -> ";
                            display += cycle.front();
                            addConflict("cycle", "error",
                                        "Hard initialization cycle: " + display,
                                        cycle,
                                        {"Mark one edge as 'deferred' for two-phase startup",
                                         "Disable one extension in the cycle"});
                        }
                    }
                }
            }
            stack.pop_back();
            color[u] = 2;
        };
        for (const auto* mp : active) {
            if (color[mp->id] == 0) dfs(mp->id);
        }
    }

    // Compiler & SDK capability checks (warnings only; never invalidate the plan)
    for (const auto* mp : active) {
        const auto& m = *mp;
        for (const auto& cReq : m.requiresCompilers) {
            const std::string want = toLowerCopy(cReq.id);
            if (want.empty() || want == "cmake" || want == "ninja") continue;
            bool ok = false;
            for (const auto& tc : inventory.toolchains()) {
                if (tc.complete && toLowerCopy(tc.compilerFamily) == want &&
                    zd::toolchains::ToolchainInventory::satisfiesVersionConstraint(tc.version, cReq.constraint)) {
                    ok = true;
                    break;
                }
            }
            const std::string nodeId = "compiler:" + cReq.id;
            plan.nodes.push_back({nodeId, "compiler", !ok && !cReq.optional});
            plan.edges.push_back({m.id, nodeId, cReq.constraint.empty() ? "needs" : cReq.constraint,
                                  !ok && !cReq.optional});
            if (!ok && !cReq.optional) {
                addConflict("version_mismatch", "warning",
                            m.id + " requires compiler " + cReq.id +
                                (cReq.constraint.empty() ? "" : " " + cReq.constraint),
                            {m.id, cReq.id},
                            {"Install a matching compiler toolchain",
                             "Switch active toolchain profile"});
            }
        }
        for (const auto& sReq : m.requiresSdks) {
            const std::string want = toLowerCopy(sReq.id);
            if (want.empty()) continue;
            bool ok = false;
            for (const auto& tc : inventory.toolchains()) {
                if (tc.complete && !tc.sdkName.empty() &&
                    toLowerCopy(tc.sdkName).find(want) != std::string::npos &&
                    zd::toolchains::ToolchainInventory::satisfiesVersionConstraint(tc.sdkVersion, sReq.constraint)) {
                    ok = true;
                    break;
                }
            }
            const std::string nodeId = "sdk:" + sReq.id;
            plan.nodes.push_back({nodeId, "sdk", !ok && !sReq.optional});
            plan.edges.push_back({m.id, nodeId, sReq.constraint.empty() ? "needs" : sReq.constraint,
                                  !ok && !sReq.optional});
            if (!ok && !sReq.optional) {
                addConflict("sdk_mismatch", "warning",
                            m.id + " requires SDK " + sReq.id +
                                (sReq.constraint.empty() ? "" : " " + sReq.constraint),
                            {m.id, sReq.id},
                            {"Install matching SDK side-by-side",
                             "Isolate SDK per project profile"});
            }
        }
    }

    // Deterministic activation order: dependencies before dependents, highest priority first.
    {
        std::unordered_map<std::string, int> indegree;
        std::set<std::string> emitted;
        for (const auto* mp : active) indegree[mp->id] = 0;
        for (const auto& [dep, dependents] : hardAdj) {
            (void)dep;
            for (const auto& d : dependents) {
                if (indegree.count(d)) indegree[d] += 1;
            }
        }
        auto cmp = [&](const std::string& a, const std::string& b) {
            const auto* ma = byId[a];
            const auto* mb = byId[b];
            if (ma->priority != mb->priority) return ma->priority > mb->priority;
            return a < b;
        };
        std::vector<std::string> ready;
        for (const auto* mp : active) {
            if (indegree[mp->id] == 0) ready.push_back(mp->id);
        }
        while (!ready.empty()) {
            std::sort(ready.begin(), ready.end(), cmp);
            const std::string cur = ready.front();
            ready.erase(ready.begin());
            if (!emitted.insert(cur).second) continue;
            plan.activationOrder.push_back(cur);
            auto it = hardAdj.find(cur);
            if (it == hardAdj.end()) continue;
            for (const auto& dep : it->second) {
                if (!indegree.count(dep)) continue;
                if (--indegree[dep] == 0) ready.push_back(dep);
            }
        }
        for (const auto* mp : active) {
            if (emitted.insert(mp->id).second) plan.activationOrder.push_back(mp->id);
        }
    }

    // Deduplicate compiler/SDK node entries while preserving conflict flags
    {
        std::unordered_map<std::string, GraphNode> merged;
        std::vector<GraphNode> ordered;
        for (const auto& n : plan.nodes) {
            auto it = merged.find(n.id);
            if (it == merged.end()) {
                merged[n.id] = n;
                ordered.push_back(n);
            } else if (n.hasConflict) {
                it->second.hasConflict = true;
            }
        }
        for (auto& n : ordered) {
            n.hasConflict = n.hasConflict || conflictNodeIds.count(n.id) > 0;
        }
        plan.nodes = std::move(ordered);
    }

    if (plan.conflicts.empty()) {
        plan.rawSummary = "No conflicts detected (fallback analyzer).";
    } else if (plan.valid) {
        plan.rawSummary = std::to_string(plan.conflicts.size()) + " warning(s) detected (fallback analyzer).";
    } else {
        plan.rawSummary = std::to_string(plan.conflicts.size()) + " conflict(s) detected.";
    }
    return plan;
}

} // namespace zd::extensions
