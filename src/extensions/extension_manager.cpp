// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/extension_manager.hpp"

#include "json.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <set>
#include <sstream>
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

ExtensionKind parseKind(const std::string& k) {
    if (k == "compiler") return ExtensionKind::CompilerToolchain;
    if (k == "sdk") return ExtensionKind::Sdk;
    if (k == "build") return ExtensionKind::BuildProvider;
    if (k == "lsp") return ExtensionKind::LanguageService;
    if (k == "debugger") return ExtensionKind::Debugger;
    if (k == "analyzer") return ExtensionKind::Analyzer;
    if (k == "ai") return ExtensionKind::AiProvider;
    if (k == "tool") return ExtensionKind::ToolIntegration;
    return ExtensionKind::IdeFeature;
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

    DWORD written = 0;
    WriteFile(inWrite, stdinJson.data(), static_cast<DWORD>(stdinJson.size()), &written, nullptr);
    CloseHandle(inWrite);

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
    json doc = json::parse(jsonText, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) return false;

    out.planId = doc.value("plan_id", std::string{"plan-local"});
    out.valid = doc.value("valid", true);
    out.rawSummary = doc.value("summary", std::string{});

    out.activationOrder.clear();
    if (doc.contains("activation_order") && doc["activation_order"].is_array()) {
        for (const auto& s : doc["activation_order"]) {
            if (s.is_string()) out.activationOrder.push_back(s.get<std::string>());
        }
    }
    out.cycles.clear();
    if (doc.contains("cycles") && doc["cycles"].is_array()) {
        for (const auto& cyc : doc["cycles"]) {
            if (!cyc.is_array()) continue;
            std::vector<std::string> path;
            for (const auto& s : cyc) {
                if (s.is_string()) path.push_back(s.get<std::string>());
            }
            if (!path.empty()) out.cycles.push_back(std::move(path));
        }
    }
    out.conflicts.clear();
    if (doc.contains("conflicts") && doc["conflicts"].is_array()) {
        for (const auto& c : doc["conflicts"]) {
            if (!c.is_object()) continue;
            ConflictItem ci;
            ci.kind = c.value("kind", std::string{"conflict"});
            ci.severity = c.value("severity", std::string{"error"});
            ci.summary = c.value("summary", std::string{});
            if (c.contains("involved_ids") && c["involved_ids"].is_array()) {
                for (const auto& id : c["involved_ids"]) {
                    if (id.is_string()) ci.involvedIds.push_back(id.get<std::string>());
                }
            }
            if (c.contains("suggested_actions") && c["suggested_actions"].is_array()) {
                for (const auto& a : c["suggested_actions"]) {
                    if (a.is_string()) ci.suggestedActions.push_back(a.get<std::string>());
                }
            }
            out.conflicts.push_back(std::move(ci));
        }
    }
    out.nodes.clear();
    if (doc.contains("nodes") && doc["nodes"].is_array()) {
        for (const auto& n : doc["nodes"]) {
            if (!n.is_object()) continue;
            out.nodes.push_back({
                n.value("id", std::string{}),
                n.value("kind", std::string{"extension"}),
                n.value("has_conflict", false),
            });
        }
    }
    out.edges.clear();
    if (doc.contains("edges") && doc["edges"].is_array()) {
        for (const auto& e : doc["edges"]) {
            if (!e.is_object()) continue;
            out.edges.push_back({
                e.value("from", std::string{}),
                e.value("to", std::string{}),
                e.value("label", std::string{}),
                e.value("conflict", false),
            });
        }
    }
    return true;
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
        {{"zd.build.cmake", "", true, false}}, {{"clang", ""}}, {}, {}, {"lsp.cpp"}, {}, {}, 75, LifecycleState::Enabled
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

bool ExtensionManager::parseManifestJson(const std::string& jsonText, ExtensionManifest& out) {
    json doc = json::parse(jsonText, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) return false;
    out.id = doc.value("id", std::string{});
    if (out.id.empty()) return false;
    out.displayName = doc.value("displayName", out.id);
    out.version = doc.value("version", std::string{"1.0.0"});
    out.kind = parseKind(doc.value("kind", std::string{"ide"}));
    out.priority = doc.value("priority", 50);
    out.state = LifecycleState::Enabled;

    auto readStrings = [&](const char* key, std::vector<std::string>& dst) {
        dst.clear();
        if (doc.contains(key) && doc[key].is_array()) {
            for (const auto& v : doc[key]) {
                if (v.is_string()) dst.push_back(v.get<std::string>());
            }
        }
    };
    auto readReqs = [&](const char* key, std::vector<ExtensionRequirement>& dst) {
        dst.clear();
        if (doc.contains(key) && doc[key].is_array()) {
            for (const auto& v : doc[key]) {
                if (v.is_string()) {
                    dst.push_back({v.get<std::string>(), "", false, false});
                } else if (v.is_object()) {
                    dst.push_back({
                        v.value("id", std::string{}),
                        v.value("constraint", std::string{}),
                        v.value("optional", false),
                        v.value("deferred", false),
                    });
                }
            }
        }
    };

    readStrings("capabilities", out.capabilities);
    readStrings("conflictsWith", out.conflictsWith);
    readStrings("provides", out.provides);
    readStrings("ownsTargets", out.ownsTargets);
    readStrings("ownsFiles", out.ownsFiles);
    readReqs("requiresExtensions", out.requiresExtensions);
    readReqs("requiresCompilers", out.requiresCompilers);
    readReqs("requiresSdks", out.requiresSdks);
    return true;
}

std::size_t ExtensionManager::scanExtensionsDir(const std::filesystem::path& dir) {
    std::error_code ec;
    if (dir.empty() || !std::filesystem::is_directory(dir, ec)) return 0;
    std::size_t loaded = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (!entry.is_directory(ec)) continue;
        const auto mf = entry.path() / "manifest.json";
        if (!std::filesystem::is_regular_file(mf, ec)) continue;
        std::ifstream in(mf, std::ios::binary);
        if (!in) continue;
        std::ostringstream ss;
        ss << in.rdbuf();
        ExtensionManifest m;
        if (parseManifestJson(ss.str(), m)) {
            upsertManifest(std::move(m));
            ++loaded;
        }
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

    // Deterministic lightweight fallback if zd-resolve binary is absent
    ResolutionPlan plan;
    plan.planId = "plan-fallback";
    std::unordered_map<std::string, std::string> targetOwner;
    std::unordered_map<std::string, std::string> fileOwner;
    std::set<std::string> conflictNodeIds;

    for (const auto& m : manifests_) {
        if (m.state == LifecycleState::Disabled) continue;
        plan.activationOrder.push_back(m.id);
        for (const auto& t : m.ownsTargets) {
            if (auto it = targetOwner.find(t); it != targetOwner.end()) {
                plan.valid = false;
                conflictNodeIds.insert(it->second);
                conflictNodeIds.insert(m.id);
                plan.conflicts.push_back({
                    "target_overlap", "error",
                    "Duplicate target '" + t + "' claimed by " + it->second + " and " + m.id,
                    {it->second, m.id},
                    {"Keep higher priority provider", "Disable one extension", "Isolate into separate profiles"},
                });
            } else {
                targetOwner[t] = m.id;
            }
            plan.edges.push_back({m.id, "target:" + t, "owns", conflictNodeIds.count(m.id) > 0});
        }
        for (const auto& f : m.ownsFiles) {
            if (auto it = fileOwner.find(f); it != fileOwner.end()) {
                plan.valid = false;
                conflictNodeIds.insert(it->second);
                conflictNodeIds.insert(m.id);
                plan.conflicts.push_back({
                    "file_collision", "error",
                    "File ownership collision on '" + f + "' between " + it->second + " and " + m.id,
                    {it->second, m.id},
                    {"Isolate both environments", "Expose via named toolchain profiles"},
                });
            } else {
                fileOwner[f] = m.id;
            }
        }
        plan.nodes.push_back({m.id, "extension", conflictNodeIds.count(m.id) > 0});
    }
    plan.rawSummary = plan.valid ? "No conflicts detected (fallback analyzer)."
                                 : (std::to_string(plan.conflicts.size()) + " conflict(s) detected.");
    return plan;
}

} // namespace zd::extensions
