// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

struct SocketEntry {
    std::string protocol;     // "TCP", "UDP"
    std::string localAddr;
    std::uint16_t localPort = 0;
    std::string remoteAddr;
    std::uint16_t remotePort = 0;
    std::string state;        // "LISTENING", "ESTABLISHED", "TIME_WAIT", etc.
    std::uint32_t pid = 0;
    std::string processName;
    bool isDevPort = false;
};

/// Local Network, Port & Socket Monitor (`zd.net.socket_monitor`).
class SocketMonitor {
  public:
    static constexpr const char* kExtensionId = "zd.net.socket_monitor";

    void registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse = nullptr);

    /// Enumerates live TCP/UDP sockets on the host OS under SharedRead lease.
    std::vector<SocketEntry> scanActiveSockets(zd::resolver::OperationCoordinator& coordinator,
                                               zd::events::EventHub* pulse = nullptr) const;

    /// Parses `netstat -ano` output into structured SocketEntry rows (testable cross-platform).
    static std::vector<SocketEntry> parseNetstatOutput(const std::string& rawOutput);

    /// Flags common local dev/debug server ports (e.g. 3000, 5173, 8000, 8080, 9229, 11434).
    static bool isCommonDevPort(std::uint16_t port);

    /// Saves a JSON snapshot report atomically via WAL under ExclusiveWrite lease.
    bool exportSnapshotJson(const std::filesystem::path& outPath,
                            const std::vector<SocketEntry>& entries,
                            zd::preservation::PreservationService& preservation,
                            zd::resolver::OperationCoordinator& coordinator,
                            zd::events::EventHub* pulse = nullptr,
                            std::string* errorOut = nullptr) const;
};

} // namespace zd::extensions
