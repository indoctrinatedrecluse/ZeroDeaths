// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/ai_chat_suite.hpp"

#include "extensions/cli_exec.hpp"
#include "util/win_proc.hpp"
#include "lsp/clangd_bridge.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace zd::extensions {

namespace {

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::vector<std::filesystem::path> candidateDirsFor(const std::string& exeName) {
    std::vector<std::filesystem::path> dirs;
#ifdef _WIN32
    if (const char* la = std::getenv("LOCALAPPDATA")) {
        const std::filesystem::path base(la);
        if (exeName == "agy") {
            dirs.push_back(base / "agy" / "bin");
        } else if (exeName == "copilot") {
            dirs.push_back(base / "Programs" / "Microsoft VS Code" / "bin" / "copilot-shim");
            dirs.push_back(base / "Programs" / "Microsoft VS Code Insiders" / "bin" / "copilot-shim");
        }
    }
    if (const char* up = std::getenv("USERPROFILE")) {
        const std::filesystem::path base(up);
        if (exeName == "qoder") dirs.push_back(base / ".qoder" / "entry");
        if (exeName == "agy") dirs.push_back(base / ".agy" / "bin");
    }
    if (const char* ap = std::getenv("APPDATA")) {
        dirs.push_back(std::filesystem::path(ap) / "npm");
    }
#else
    (void)exeName;
#endif
    return dirs;
}

bool looksLikeMissingShimError(const std::string& combined) {
    const std::string low = toLower(combined);
    return low.find("was not found") != std::string::npos ||
           low.find("not recognized") != std::string::npos ||
           low.find("command not found") != std::string::npos;
}

} // namespace

void AiChatSuite::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    auto addExt = [&](const char* id, const char* name, const char* provides,
                      const char* target, int prio, const char* reqId) {
        ExtensionManifest m;
        m.id = id;
        m.displayName = name;
        m.version = "1.0.0";
        m.kind = ExtensionKind::AiProvider;
        m.capabilities = {"ai.chat", "process.spawn", "workspace.read"};
        if (reqId) m.requiresExtensions = {{reqId, "", true, true}};
        m.provides = {provides};
        m.ownsTargets = {target};
        m.priority = prio;
        m.state = LifecycleState::Enabled;
        foundry.upsertManifest(std::move(m));
    };

    addExt(kExtensionId, "AI Chat (Multi-Provider & Vault)", "ai.chat", "ai_chat_panel", 56, "zd.ai.sidecar");
    addExt(kAntigravityId, "Antigravity ACP Client", "ai.antigravity", "ai_antigravity_panel", 57, kExtensionId);
    addExt(kQoderId, "Qoder CLI Agent Wrapper", "ai.qoder", "ai_qoder_panel", 58, kExtensionId);
    addExt(kCopilotId, "GitHub Copilot CLI Wrapper", "ai.copilot", "ai_copilot_panel", 58, kExtensionId);

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.ai_chat";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "AI_CHAT_SUITE_READY";
        ev.title = "AI Chat Suite loaded (API Vault + Antigravity/Qoder/Copilot)";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

std::vector<CliAgentSpec> AiChatSuite::subscriptionSpecs() {
    const std::string tosBase =
        "Wrapping a subscription-based CLI inside a third-party IDE may be a grey area under "
        "the provider's Terms of Service. You proceed at your own risk; Zero Deaths does not "
        "store subscription passwords or bypass authentication.";
    return {
        {
            kAntigravityId, "Antigravity", "agy", "acp", "Turbo",
            "Install Antigravity CLI (agy) from Google Antigravity docs or via winget/installer, then add to PATH.",
            "agy auth login",
            "1. Click 'Open Sign-In Terminal' below (runs `agy auth login` or `agy acp`).\n"
            "2. Sign in manually in your browser with your personal or business Google account that has an active Antigravity / Google AI Pro / Ultra plan.\n"
            "3. Return here and click 'Refresh Status'.",
            tosBase
        },
        {
            kQoderId, "Qoder", "qoder", "acp", "Auto",
            "Install Qoder CLI from Qoder installer/docs and ensure `qoder` is on PATH.",
            "qoder auth login",
            "1. Click 'Open Sign-In Terminal' below.\n"
            "2. Complete manual Qoder account sign-in in your browser.\n"
            "3. Return here and click 'Refresh Status'.",
            tosBase
        },
        {
            kCopilotId, "GitHub Copilot", "copilot", "", "Auto",
            "Install GitHub Copilot CLI (`winget install GitHub.Copilot` or `gh extension install github/gh-copilot`).",
            "copilot auth login",
            "1. Click 'Open Sign-In Terminal' below.\n"
            "2. Sign in manually with your GitHub account that has an active Copilot subscription.\n"
            "3. Return here and click 'Refresh Status'.",
            tosBase
        },
    };
}

const CliAgentSpec* AiChatSuite::findSpec(const std::string& id) {
    static const auto specs = subscriptionSpecs();
    for (const auto& s : specs) {
        if (s.id == id) return &s;
    }
    return nullptr;
}

const char* AiChatSuite::unrestrictedModeLabel(const std::string& agentId) {
    if (agentId == kAntigravityId) return "Turbo";
    if (agentId == kQoderId || agentId == kCopilotId) return "Auto";
    return "YOLO";
}

CliAgentStatus AiChatSuite::validateManualExe(const CliAgentSpec& spec,
                                              const std::filesystem::path& exePath) {
    CliAgentStatus st;
    st.id = spec.id;
    st.exePath = exePath;
    std::error_code ec;
    if (exePath.empty() || !std::filesystem::is_regular_file(exePath, ec)) {
        st.error = "File does not exist.";
        return st;
    }
    const std::string fname = toLower(exePath.filename().string());
    if (fname.find(toLower(spec.exeName)) == std::string::npos) {
        st.error = "Selected file name does not look like '" + spec.exeName + "'.";
        return st;
    }
    st.installed = true;
    // Validate by running `<exe> --version`
    std::string runExe = exePath.string();
    detail::CliOutput out;
#ifdef _WIN32
    const std::string extLower = toLower(exePath.extension().string());
    if (extLower == ".cmd" || extLower == ".bat") {
        if (runExe.find_first_of(std::string("\"%!;") + static_cast<char>(13) + static_cast<char>(10)) != std::string::npos) {
            st.validated = false;
            st.error = "Refusing to run batch shim with unsafe characters in its path.";
            return st;
        }
        const std::wstring wpath = zd::util::utf8ToWide(runExe);
        const std::wstring cmd = L"cmd.exe /d /v:off /s /c \"\"" + wpath + L"\" --version\"";
        const auto cap = zd::util::runProcessCapture(cmd, {}, 6000);
        out.started = cap.started;
        out.exitCode = cap.exitCode;
        out.stdoutText = cap.stdoutText;
        out.stderrText = cap.stderrText;
    } else {
        out = detail::runCliQuiet({}, runExe, {"--version"}, 6000);
    }
#else
    out = detail::runCliQuiet({}, runExe, {"--version"}, 6000);
#endif
    const std::string combined = detail::trimCli(out.stdoutText + "\n" + out.stderrText);
    if (!out.started || out.exitCode != 0 || looksLikeMissingShimError(combined)) {
        st.validated = false;
        st.error = combined.empty() ? "CLI did not respond cleanly to --version." : combined;
        return st;
    }
    st.validated = true;
    st.version = detail::trimCli(out.stdoutText.empty() ? out.stderrText : out.stdoutText);
    // Keep only first line for compact UI display
    const auto nl = st.version.find('\n');
    if (nl != std::string::npos) st.version.resize(nl);
    st.version = detail::trimCli(st.version);
    st.loggedInHint = true; // CLI validated runnable; user can confirm auth explicitly
    return st;
}

CliAgentStatus AiChatSuite::probeCliAgent(const std::string& agentId,
                                          const std::string& manualOverridePath,
                                          zd::resolver::OperationCoordinator& coordinator,
                                          zd::events::EventHub* pulse) const {
    CliAgentStatus st;
    st.id = agentId;
    const auto* spec = findSpec(agentId);
    if (!spec) {
        st.error = "Unknown CLI agent spec.";
        return st;
    }
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) {
        st.error = "AI suite probe already running.";
        return st;
    }

    if (!manualOverridePath.empty()) {
        st = validateManualExe(*spec, manualOverridePath);
    } else if (auto found = zd::lsp::findExecutable(spec->exeName, candidateDirsFor(spec->exeName))) {
        st = validateManualExe(*spec, *found);
    } else {
        st.error = spec->exeName + " not found on PATH.";
    }
    coordinator.release(lease);

    if (pulse && !st.validated) {
        zd::events::PulseEvent ev;
        ev.source = "ext.ai_chat";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Warning;
        ev.code = "CLI_AGENT_NOT_READY";
        ev.title = spec->displayName + " CLI not ready: " + st.error;
        ev.dedupKey = "ai.cli." + spec->exeName;
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return st;
}

bool AiChatSuite::installCliAgentSilent(const std::string& agentId,
                                        zd::resolver::OperationCoordinator& coordinator,
                                        zd::events::EventHub* pulse,
                                        std::string& messageOut) const {
    const auto* spec = findSpec(agentId);
    if (!spec) {
        messageOut = "Unknown CLI agent.";
        return false;
    }
    auto lease = coordinator.tryAcquire("sdk.ai." + spec->exeName, agentId,
                                        zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        messageOut = "Installation already running.";
        return false;
    }

    bool ok = false;
    std::string detailMsg;
#ifdef _WIN32
    if (agentId == kCopilotId) {
        if (auto winget = zd::lsp::findExecutable("winget")) {
            const auto proc = detail::runCliQuiet(
                {}, winget->string(),
                {"install", "--id", "GitHub.Copilot", "-e", "--silent",
                 "--accept-package-agreements", "--accept-source-agreements"},
                180000);
            ok = proc.started && proc.exitCode == 0;
            detailMsg = ok ? "Installed GitHub Copilot CLI via winget."
                           : detail::trimCli(proc.stderrText.empty() ? proc.stdoutText : proc.stderrText);
        } else {
            detailMsg = "winget not found. " + spec->installHint;
        }
    } else {
        detailMsg = spec->installHint;
    }
#else
    detailMsg = spec->installHint;
#endif
    coordinator.release(lease);

    messageOut = detailMsg.empty() ? spec->installHint : detailMsg;
    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.ai_chat";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = ok ? zd::events::EventSeverity::Info : zd::events::EventSeverity::Warning;
        ev.code = ok ? "CLI_AGENT_INSTALLED" : "CLI_AGENT_INSTALL_INFO";
        ev.title = messageOut;
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return ok;
}

} // namespace zd::extensions
