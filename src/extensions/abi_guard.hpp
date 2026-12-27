// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

struct AbiStructField {
    std::string type;
    std::string name;
    std::size_t size = 0;
    std::size_t offset = 0;
};

struct AbiStructInfo {
    std::string name;
    std::size_t size = 0;
    std::size_t align = 1;
    int line = 0;
    std::vector<AbiStructField> fields;
};

struct AbiSnapshot {
    bool ok = false;
    std::string error;
    std::string label;
    std::vector<std::string> symbols;
    std::vector<AbiStructInfo> structs;
};

enum class AbiSeverity {
    Info,
    Warning,
    Breaking
};

struct AbiFinding {
    AbiSeverity severity = AbiSeverity::Info;
    std::string category;
    std::string subject;
    std::string detail;
    std::string resourceFile;
    int resourceLine = 0;
};

struct AbiComparison {
    bool ok = false;
    std::string error;
    std::vector<AbiFinding> findings;
    int breaking = 0;
    int warnings = 0;
    int info = 0;
};

/// ABI & Public API Compatibility Checker (`zd.cpp.abi_guard`).
class AbiGuard {
  public:
    static constexpr const char* kExtensionId = "zd.cpp.abi_guard";
    static constexpr const char* kResourceKey = "cpp.abi_guard";
    static constexpr const char* kPulseSource = "ext.abi_guard";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static std::vector<std::string> parseExportedSymbols(const std::string& dumpText);
    static std::vector<AbiStructInfo> parsePublicStructs(const std::string& headersSource,
                                                         std::size_t packValue = 0);
    static AbiSnapshot capture(const std::vector<std::filesystem::path>& headers,
                               const std::string& symbolDumpText,
                               const std::string& label = {});
    static std::string toJson(const AbiSnapshot& snapshot);
    static bool fromJson(const std::string& jsonText, AbiSnapshot& out,
                         std::string* errorOut = nullptr);
    static AbiComparison compare(const AbiSnapshot& baseline, const AbiSnapshot& current);
    static std::string toMarkdown(const AbiComparison& comparison,
                                  const std::string& baselineLabel,
                                  const std::string& currentLabel);
    static const char* severityLabel(AbiSeverity s);

    AbiComparison compareAndNotify(const AbiSnapshot& baseline,
                                   const AbiSnapshot& current,
                                   zd::events::EventHub* pulse = nullptr) const;

    bool saveBaseline(const std::filesystem::path& path,
                      const AbiSnapshot& snapshot,
                      zd::preservation::PreservationService& preservation,
                      zd::resolver::OperationCoordinator& coordinator,
                      zd::events::EventHub* pulse = nullptr,
                      std::string* errorOut = nullptr);

    bool loadBaseline(const std::filesystem::path& path,
                      AbiSnapshot& out,
                      zd::resolver::OperationCoordinator& coordinator,
                      zd::events::EventHub* pulse = nullptr,
                      std::string* errorOut = nullptr);

    bool exportReport(const std::filesystem::path& path,
                      const AbiComparison& comparison,
                      const std::string& baselineLabel,
                      const std::string& currentLabel,
                      zd::preservation::PreservationService& preservation,
                      zd::resolver::OperationCoordinator& coordinator,
                      zd::events::EventHub* pulse = nullptr,
                      std::string* errorOut = nullptr);
};

} // namespace zd::extensions
