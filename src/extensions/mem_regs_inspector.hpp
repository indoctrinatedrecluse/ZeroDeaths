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

struct RegisterSnapshot {
    std::string name;
    std::string valueHex;
    bool changed = false;
};

struct MemoryWatchPin {
    std::string label;
    std::string exprOrAddress;
    std::size_t byteCount = 64;
};

struct DecodedScalarView {
    std::uint8_t u8 = 0;
    std::uint16_t u16 = 0;
    std::uint32_t u32 = 0;
    std::int32_t i32 = 0;
    std::uint64_t u64 = 0;
    float f32 = 0.0f;
    double f64 = 0.0;
};

/// Interactive Memory & Register Inspector (`zd.debug.mem_regs`).
class MemRegsInspector {
  public:
    static constexpr const char* kExtensionId = "zd.debug.mem_regs";

    void registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse = nullptr);

    /// Parses LLDB/GDB hex memory dumps (e.g. `0x1000: 0x41 0x42 ...` or `1000: 41 42 ...`).
    static std::vector<std::uint8_t> parseHexDumpBytes(const std::string& rawDump,
                                                       std::uint64_t* outBaseAddress = nullptr);

    /// Parses LLDB/GDB register read output (`rax = 0x0000...` or `rax  0x...`).
    static std::vector<RegisterSnapshot> parseRegisters(const std::string& rawRegs,
                                                        const std::vector<RegisterSnapshot>& previous = {});

    /// Computes indices of bytes that changed between `prev` and `curr`.
    static std::vector<bool> diffBytes(const std::vector<std::uint8_t>& prev,
                                       const std::vector<std::uint8_t>& curr);

    /// Decodes little-endian scalars starting at `offset` in `bytes`.
    static DecodedScalarView decodeAt(const std::vector<std::uint8_t>& bytes, std::size_t offset);

    void addPin(MemoryWatchPin pin);
    void removePin(std::size_t index);
    const std::vector<MemoryWatchPin>& pins() const { return pins_; }

    bool savePins(const std::filesystem::path& path,
                  zd::preservation::PreservationService& preservation,
                  zd::resolver::OperationCoordinator& coordinator,
                  zd::events::EventHub* pulse = nullptr,
                  std::string* errorOut = nullptr) const;
    bool loadPins(const std::filesystem::path& path);

  private:
    std::vector<MemoryWatchPin> pins_;
};

} // namespace zd::extensions
