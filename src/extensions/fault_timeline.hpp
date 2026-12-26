// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

struct FaultRecord {
    std::string signature;
    std::string kind;      // "use-after-free", "buffer-overflow", "data-race", "null-deref", "ub", "leak", "crash"
    std::string severity;  // "critical", "error", "warning"
    std::string summary;
    std::string file;
    int line = 0;
    std::string rawTrace;
    int occurrences = 1;
};

/// Fault Timeline & Self-Heal Classifier (`zd.quality.fault_timeline`).
class FaultTimeline {
  public:
    static constexpr const char* kExtensionId = "zd.quality.fault_timeline";

    void registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse = nullptr);

    /// Classifies an ASan/UBSan/TSan/MSan/SEH/LLDB crash log into structured FaultRecords.
    static std::vector<FaultRecord> parseAndClassify(const std::string& logText);

    /// Records a parsed fault (deduplicating by signature and incrementing occurrence count).
    void ingest(const FaultRecord& rec, zd::events::EventHub* pulse = nullptr);
    void clear();
    const std::vector<FaultRecord>& records() const { return records_; }

    /// Formats a rich prompt suitable for launching an Autonomous Agent Fix Mission.
    static std::string buildFixMissionPrompt(const FaultRecord& rec);

    bool saveToFile(const std::filesystem::path& path,
                    zd::preservation::PreservationService& preservation,
                    zd::resolver::OperationCoordinator& coordinator,
                    zd::events::EventHub* pulse = nullptr,
                    std::string* errorOut = nullptr) const;
    bool loadFromFile(const std::filesystem::path& path);

  private:
    std::vector<FaultRecord> records_;
};

} // namespace zd::extensions
