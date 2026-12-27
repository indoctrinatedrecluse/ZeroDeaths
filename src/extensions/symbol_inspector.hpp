// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "resolver/operation_coordinator.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

struct BinarySectionInfo {
    std::string name;
    std::uint64_t virtualAddress = 0;
    std::uint64_t virtualSize = 0;
    std::uint64_t rawSize = 0;
    std::string characteristics;
};

struct BinarySymbolInfo {
    std::string kind; // "import", "export", "symbol"
    std::string module;
    std::string name;
    std::uint64_t address = 0;
};

struct BinaryInspectionReport {
    bool ok = false;
    std::string error;
    std::string path;
    std::string format;       // "PE", "ELF", "Unknown"
    std::string architecture; // "x64", "x86", "ARM64", etc.
    std::string subsystem;
    std::uint64_t fileSize = 0;
    std::uint64_t entryPointRva = 0;
    bool is64Bit = false;
    std::vector<BinarySectionInfo> sections;
    std::vector<std::string> importedDlls;
    std::vector<BinarySymbolInfo> symbols;
};

/// Real PE/ELF binary header, section, and import/symbol table inspector (`zd.debug.symbols`).
class SymbolInspector {
  public:
    static constexpr const char* kExtensionId = "zd.debug.symbols";
    static constexpr const char* kResourceKey = "debug.symbols";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    /// Pure parser for raw PE or ELF bytes (reads headers, sections, PE imports).
    static BinaryInspectionReport parseBinaryBytes(const std::vector<std::uint8_t>& bytes,
                                                   const std::string& label = {});

    /// Parses `llvm-nm` or `dumpbin /EXPORTS` text output into `BinarySymbolInfo` entries.
    static std::vector<BinarySymbolInfo> parseNmSymbols(const std::string& nmOutput,
                                                        std::size_t maxCount = 250);

    BinaryInspectionReport inspectFile(const std::filesystem::path& filePath,
                                       const std::string& llvmNmExe,
                                       zd::resolver::OperationCoordinator& coordinator,
                                       zd::events::EventHub* pulse = nullptr) const;
};

} // namespace zd::extensions
