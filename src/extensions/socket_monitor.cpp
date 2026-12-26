// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/socket_monitor.hpp"

#include "extensions/cli_exec.hpp"
#include "json.hpp"

#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>
#include <unordered_map>

namespace zd::extensions {

namespace {

using json = nlohmann::json;

void emitSocketEvent(zd::events::EventHub* pulse,
                     zd::events::EventSeverity sev,
                     const std::string& code,
                     const std::string& title,
                     const std::string& msg,
                     const std::string& dedupKey = {}) {
    if (!pulse) return;
    zd::events::PulseEvent ev;
    ev.source = "ext.socket_monitor";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = sev;
    ev.code = code;
    ev.title = title;
    ev.message = msg;
    ev.dedupKey = dedupKey;
    ev.actions = {"inspect_extensions"};
    pulse->publish(std::move(ev));
}

void splitHostPort(const std::string& endpoint, std::string& host, std::uint16_t& port) {
    host = endpoint;
    port = 0;
    const auto colon = endpoint.rfind(':');
    if (colon == std::string::npos) return;
    host = endpoint.substr(0, colon);
    const std::string pstr = endpoint.substr(colon + 1);
    if (pstr == "*" || pstr.empty()) {
        port = 0;
        return;
    }
    try {
        const unsigned long v = std::stoul(pstr);
        if (v <= 65535) port = static_cast<std::uint16_t>(v);
    } catch (...) {
    }
}

std::unordered_map<std::uint32_t, std::string> loadProcessNames() {
    std::unordered_map<std::uint32_t, std::string> map;
#ifdef _WIN32
    const auto r = detail::runCliQuiet({}, "tasklist", {"/FO", "CSV", "/NH"}, 5000);
    if (!r.started || r.exitCode != 0) return map;
    std::istringstream iss(r.stdoutText);
    std::string line;
    while (std::getline(iss, line)) {
        // "name.exe","1234",...
        if (line.size() < 5 || line.front() != '"') continue;
        const auto q1 = line.find('"', 1);
        if (q1 == std::string::npos) continue;
        const std::string name = line.substr(1, q1 - 1);
        const auto q2 = line.find('"', q1 + 1);
        if (q2 == std::string::npos) continue;
        const auto q3 = line.find('"', q2 + 1);
        if (q3 == std::string::npos) continue;
        try {
            const auto pid = static_cast<std::uint32_t>(std::stoul(line.substr(q2 + 1, q3 - q2 - 1)));
            map[pid] = name;
        } catch (...) {
        }
    }
#endif
    return map;
}

} // namespace

void SocketMonitor::registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Local Network, Port & Socket Monitor";
    m.version = "1.0.0";
    m.kind = ExtensionKind::ToolIntegration;
    m.capabilities = {"net.inspect", "process.read", "workspace.write"};
    m.provides = {"net.socket_monitor", "net.port_scanner"};
    m.ownsTargets = {"socket_monitor_panel"};
    m.priority = 53;
    m.state = LifecycleState::Enabled;
    extMgr.upsertManifest(std::move(m));

    emitSocketEvent(pulse, zd::events::EventSeverity::Info, "SOCKET_MONITOR_READY",
                    "Socket & Port Monitor loaded",
                    "Inspect active TCP/UDP listeners, dev-server ports, and owning PIDs.",
                    "ext.socket_monitor.ready");
}

bool SocketMonitor::isCommonDevPort(std::uint16_t port) {
    static const std::set<std::uint16_t> kDevPorts = {
        3000, 3001, 4000, 4200, 5000, 5173, 5174, 5432, 6379,
        8000, 8080, 8081, 8443, 8888, 9000, 9222, 9229, 11434, 27017,
    };
    return kDevPorts.count(port) > 0;
}

std::vector<SocketEntry> SocketMonitor::parseNetstatOutput(const std::string& rawOutput) {
    std::vector<SocketEntry> out;
    std::istringstream iss(rawOutput);
    std::string line;
    while (std::getline(iss, line)) {
        std::istringstream tok(line);
        std::string proto;
        if (!(tok >> proto)) continue;
        std::string upProto = proto;
        std::transform(upProto.begin(), upProto.end(), upProto.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        if (upProto != "TCP" && upProto != "UDP") continue;

        std::string localEp, remoteEp, stateOrPid, maybePid;
        if (!(tok >> localEp >> remoteEp >> stateOrPid)) continue;

        SocketEntry e;
        e.protocol = upProto;
        splitHostPort(localEp, e.localAddr, e.localPort);
        splitHostPort(remoteEp, e.remoteAddr, e.remotePort);

        if (upProto == "TCP") {
            e.state = stateOrPid;
            if (tok >> maybePid) {
                try {
                    e.pid = static_cast<std::uint32_t>(std::stoul(maybePid));
                } catch (...) {
                }
            }
        } else {
            e.state = "BOUND";
            try {
                e.pid = static_cast<std::uint32_t>(std::stoul(stateOrPid));
            } catch (...) {
            }
        }
        e.isDevPort = isCommonDevPort(e.localPort);
        out.push_back(std::move(e));
    }
    return out;
}

std::vector<SocketEntry> SocketMonitor::scanActiveSockets(
    zd::resolver::OperationCoordinator& coordinator,
    zd::events::EventHub* pulse) const {
    const auto lease = coordinator.tryAcquire("ext:socket_monitor:scan", kExtensionId,
                                              zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return {};

#ifdef _WIN32
    const auto r = detail::runCliQuiet({}, "netstat", {"-ano"}, 6000);
#else
    const auto r = detail::runCliQuiet({}, "netstat", {"-tunap"}, 6000);
#endif
    auto entries = r.started ? parseNetstatOutput(r.stdoutText) : std::vector<SocketEntry>{};
    const auto procs = loadProcessNames();
    coordinator.release(lease);

    for (auto& e : entries) {
        if (auto it = procs.find(e.pid); it != procs.end()) {
            e.processName = it->second;
        }
    }
    std::sort(entries.begin(), entries.end(), [](const SocketEntry& a, const SocketEntry& b) {
        if (a.isDevPort != b.isDevPort) return a.isDevPort > b.isDevPort;
        if (a.state == "LISTENING" && b.state != "LISTENING") return true;
        if (a.state != "LISTENING" && b.state == "LISTENING") return false;
        return a.localPort < b.localPort;
    });

    emitSocketEvent(pulse, zd::events::EventSeverity::Info, "SOCKET_SCAN_DONE",
                    "Socket scan complete",
                    std::to_string(entries.size()) + " active socket(s) enumerated.");
    return entries;
}

bool SocketMonitor::exportSnapshotJson(const std::filesystem::path& outPath,
                                       const std::vector<SocketEntry>& entries,
                                       zd::preservation::PreservationService& preservation,
                                       zd::resolver::OperationCoordinator& coordinator,
                                       zd::events::EventHub* pulse,
                                       std::string* errorOut) const {
    const auto lease = coordinator.tryAcquire("ext:socket_monitor:export", kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Socket export lease busy.";
        return false;
    }

    json arr = json::array();
    for (const auto& e : entries) {
        arr.push_back({
            {"protocol", e.protocol},
            {"localAddr", e.localAddr},
            {"localPort", e.localPort},
            {"remoteAddr", e.remoteAddr},
            {"remotePort", e.remotePort},
            {"state", e.state},
            {"pid", e.pid},
            {"processName", e.processName},
            {"isDevPort", e.isDevPort},
        });
    }
    const auto res = preservation.atomicSave(outPath, arr.dump(2), "socket_snapshot");
    coordinator.release(lease);
    if (!res.ok) {
        if (errorOut) *errorOut = res.error;
        emitSocketEvent(pulse, zd::events::EventSeverity::Error, "SOCKET_EXPORT_FAILED",
                        "Failed to export socket snapshot", res.error);
        return false;
    }
    emitSocketEvent(pulse, zd::events::EventSeverity::Success, "SOCKET_EXPORT_OK",
                    "Saved socket snapshot", outPath.generic_string() + " saved atomically via WAL.");
    return true;
}

} // namespace zd::extensions
