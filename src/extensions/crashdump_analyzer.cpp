// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "util/num_parse.hpp"
#include "extensions/crashdump_analyzer.hpp"

#include <fstream>
#include <regex>
#include <sstream>

namespace zd::extensions {

void CrashDumpAnalyzer::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Crash Dump & Core Analyzer";
    m.version = "1.0.0";
    m.kind = ExtensionKind::Debugger;
    m.capabilities = {"file.read", "diagnostics.publish"};
    m.requiresExtensions = {{"zd.debug.lldb", "", true, false}};
    m.provides = {"debug.crashdump"};
    m.ownsTargets = {"crashdump_provider"};
    m.priority = 52;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.crashdump";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "CRASHDUMP_READY";
        ev.title = "Crash Dump Analyzer loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

std::vector<std::string> CrashDumpAnalyzer::buildWinDbgArgs(const std::filesystem::path& dumpPath) {
    return {"-z", dumpPath.string(), "-c", "!analyze -v"};
}

std::vector<std::string> CrashDumpAnalyzer::buildLldbCoreArgs(const std::filesystem::path& corePath,
                                                              const std::filesystem::path& binaryPath) {
    std::vector<std::string> args;
    if (!binaryPath.empty()) args.push_back(binaryPath.string());
    args.push_back("-c");
    args.push_back(corePath.string());
    args.push_back("-o");
    args.push_back("bt all");
    return args;
}

std::vector<CrashFrame> CrashDumpAnalyzer::parseFrames(const std::string& logText) {
    static const std::regex kLocRe(R"(([A-Za-z]:)?[A-Za-z0-9_./\\-]+\.(?:cpp|cc|cxx|c|hpp|h):(\d+))");
    std::vector<CrashFrame> out;
    std::istringstream iss(logText);
    std::string line;
    while (std::getline(iss, line)) {
        std::smatch m;
        if (std::regex_search(line, m, kLocRe)) {
            const std::string full = m[0].str();
            const auto colon = full.rfind(':');
            const std::string file = (colon != std::string::npos) ? full.substr(0, colon) : full;
            const int ln = (colon != std::string::npos) ? zd::util::parseIntOr(full.substr(colon + 1), 0) : 0;
            out.push_back({line, file, ln});
        }
    }
    return out;
}

bool CrashDumpAnalyzer::inspectFileHeader(const std::filesystem::path& dumpPath,
                                          std::string& formatOut,
                                          std::uint64_t& sizeOut,
                                          zd::resolver::OperationCoordinator& coordinator,
                                          zd::events::EventHub* pulse) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return false;

    std::error_code ec;
    if (!std::filesystem::is_regular_file(dumpPath, ec)) {
        coordinator.release(lease);
        formatOut = "missing";
        sizeOut = 0;
        return false;
    }
    sizeOut = std::filesystem::file_size(dumpPath, ec);
    char magic[4]{};
    std::ifstream in(dumpPath, std::ios::binary);
    in.read(magic, 4);
    if (std::string(magic, 4) == "MDMP") formatOut = "Windows Minidump (MDMP)";
    else if (magic[0] == 0x7F && magic[1] == 'E' && magic[2] == 'L' && magic[3] == 'F') formatOut = "ELF Core Dump";
    else formatOut = "Unknown Binary Dump";
    coordinator.release(lease);

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.crashdump";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "CRASHDUMP_INSPECTED";
        ev.title = "Inspected dump: " + dumpPath.filename().string() + " [" + formatOut + "]";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return true;
}

} // namespace zd::extensions
