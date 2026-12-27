// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "util/num_parse.hpp"
#include "extensions/symbol_inspector.hpp"

#include "extensions/cli_exec.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <sstream>

namespace zd::extensions {

namespace {

std::uint16_t rdU16(const std::vector<std::uint8_t>& b, std::size_t off) {
    if (off + 2 > b.size()) return 0;
    return static_cast<std::uint16_t>(b[off] | (static_cast<std::uint16_t>(b[off + 1]) << 8));
}

std::uint32_t rdU32(const std::vector<std::uint8_t>& b, std::size_t off) {
    if (off + 4 > b.size()) return 0;
    return static_cast<std::uint32_t>(b[off]) |
           (static_cast<std::uint32_t>(b[off + 1]) << 8) |
           (static_cast<std::uint32_t>(b[off + 2]) << 16) |
           (static_cast<std::uint32_t>(b[off + 3]) << 24);
}

std::uint64_t rdU64(const std::vector<std::uint8_t>& b, std::size_t off) {
    return static_cast<std::uint64_t>(rdU32(b, off)) |
           (static_cast<std::uint64_t>(rdU32(b, off + 4)) << 32);
}

std::string peMachineName(std::uint16_t m) {
    switch (m) {
    case 0x8664: return "x64 (AMD64)";
    case 0x014C: return "x86 (i386)";
    case 0xAA64: return "ARM64";
    case 0x01C4: return "ARMv7";
    default: return "0x" + std::to_string(m);
    }
}

std::string peSubsystemName(std::uint16_t s) {
    switch (s) {
    case 1: return "Native";
    case 2: return "Windows GUI";
    case 3: return "Windows Console";
    case 10: return "EFI Application";
    default: return "Subsystem " + std::to_string(s);
    }
}

std::string rvaToFileOffsetStr(const std::vector<std::uint8_t>& bytes,
                               const std::vector<std::pair<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>>>& secMap,
                               std::uint32_t rva) {
    for (const auto& [va, szRaw] : secMap) {
        const auto [vsize, rawPtr] = szRaw;
        const std::uint64_t span = std::max<std::uint32_t>(vsize, 1);
        if (rva >= va && static_cast<std::uint64_t>(rva) < static_cast<std::uint64_t>(va) + span) {
            const std::size_t off = static_cast<std::size_t>(rawPtr) + (rva - va);
            if (off >= bytes.size()) return {};
            std::string s;
            for (std::size_t i = off; i < bytes.size() && bytes[i] != 0 && s.size() < 128; ++i) {
                s.push_back(static_cast<char>(bytes[i]));
            }
            return s;
        }
    }
    return {};
}

std::string formatPeChars(std::uint32_t c) {
    std::string out;
    if (c & 0x20000000) out += "X";
    if (c & 0x40000000) out += "R";
    if (c & 0x80000000) out += "W";
    if (c & 0x00000020) out += " CODE";
    if (c & 0x00000040) out += " DATA";
    return out.empty() ? "-" : out;
}

} // namespace

void SymbolInspector::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Binary PE/ELF & Symbol Inspector";
    m.version = "1.0.0";
    m.kind = ExtensionKind::Analyzer;
    m.capabilities = {"workspace.read", "process.spawn"};
    m.provides = {"debug.symbols"};
    m.ownsTargets = {"symbol_inspector_panel"};
    m.priority = 50;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.symbols";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "SYMBOL_INSPECTOR_READY";
        ev.title = "Binary Symbol Inspector loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

BinaryInspectionReport SymbolInspector::parseBinaryBytes(const std::vector<std::uint8_t>& bytes,
                                                         const std::string& label) {
    BinaryInspectionReport rep;
    rep.path = label;
    rep.fileSize = bytes.size();
    if (bytes.size() < 64) {
        rep.error = "File too small to be a PE or ELF binary.";
        return rep;
    }

    // PE ("MZ" header)
    if (bytes[0] == 'M' && bytes[1] == 'Z') {
        const std::uint32_t peOff = rdU32(bytes, 0x3C);
        if (peOff < bytes.size() && bytes.size() - peOff >= 24 &&
            bytes[peOff] == 'P' && bytes[peOff + 1] == 'E' &&
            bytes[peOff + 2] == 0 && bytes[peOff + 3] == 0) {
            rep.ok = true;
            rep.format = "PE";
            const std::uint16_t machine = rdU16(bytes, peOff + 4);
            const std::uint16_t numSec = rdU16(bytes, peOff + 6);
            const std::uint16_t optSz = rdU16(bytes, peOff + 20);
            rep.architecture = peMachineName(machine);

            const std::size_t optOff = peOff + 24;
            const std::uint16_t magic = rdU16(bytes, optOff);
            rep.is64Bit = (magic == 0x20B);
            rep.entryPointRva = rdU32(bytes, optOff + 16);
            const std::uint16_t subsystem = rdU16(bytes, optOff + 68);
            rep.subsystem = peSubsystemName(subsystem);

            // Section table
            const std::size_t secStart = optOff + optSz;
            std::vector<std::pair<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>>> secMap;
            for (std::uint16_t i = 0; i < numSec && i < 64; ++i) {
                const std::size_t so = secStart + static_cast<std::size_t>(i) * 40;
                if (so + 40 > bytes.size()) break;
                char nameBuf[9] = {};
                std::memcpy(nameBuf, &bytes[so], 8);
                BinarySectionInfo si;
                si.name = nameBuf;
                si.virtualSize = rdU32(bytes, so + 8);
                si.virtualAddress = rdU32(bytes, so + 12);
                si.rawSize = rdU32(bytes, so + 16);
                const std::uint32_t rawPtr = rdU32(bytes, so + 20);
                si.characteristics = formatPeChars(rdU32(bytes, so + 36));
                secMap.push_back({static_cast<std::uint32_t>(si.virtualAddress),
                                  {static_cast<std::uint32_t>(std::max(si.virtualSize, si.rawSize)), rawPtr}});
                rep.sections.push_back(std::move(si));
            }

            // PE Import Directory (data directory #1)
            const std::size_t ddOff = optOff + (rep.is64Bit ? 112 : 96);
            const std::size_t impDirOff = ddOff + 8;
            if (impDirOff + 8 <= bytes.size()) {
                const std::uint32_t impRva = rdU32(bytes, impDirOff);
                const std::uint32_t impSize = rdU32(bytes, impDirOff + 4);
                if (impRva > 0 && impSize >= 20) {
                    std::size_t fileOff = 0;
                    bool foundOff = false;
                    for (const auto& [va, szRaw] : secMap) {
                        if (impRva >= va &&
                            static_cast<std::uint64_t>(impRva) < static_cast<std::uint64_t>(va) + szRaw.first) {
                            fileOff = static_cast<std::size_t>(szRaw.second) + (impRva - va);
                            foundOff = true;
                            break;
                        }
                    }
                    if (foundOff) {
                        for (int k = 0; k < 128 && fileOff + 20 <= bytes.size(); ++k, fileOff += 20) {
                            const std::uint32_t nameRva = rdU32(bytes, fileOff + 12);
                            if (nameRva == 0) break;
                            const std::string dll = rvaToFileOffsetStr(bytes, secMap, nameRva);
                            if (!dll.empty()) {
                                rep.importedDlls.push_back(dll);
                                rep.symbols.push_back({"import", dll, dll, 0});
                            }
                        }
                    }
                }
            }
            return rep;
        }
    }

    // ELF ("\x7FELF")
    if (bytes[0] == 0x7F && bytes[1] == 'E' && bytes[2] == 'L' && bytes[3] == 'F') {
        rep.ok = true;
        rep.format = "ELF";
        rep.is64Bit = (bytes[4] == 2);
        const std::uint16_t eMachine = rdU16(bytes, 18);
        rep.architecture = (eMachine == 62) ? "x64 (EM_X86_64)"
                         : (eMachine == 183) ? "ARM64 (EM_AARCH64)"
                         : (eMachine == 3) ? "x86 (EM_386)"
                                           : ("ELF machine " + std::to_string(eMachine));
        rep.subsystem = (bytes[4] == 2) ? "ELF64" : "ELF32";
        rep.entryPointRva = rep.is64Bit ? rdU64(bytes, 24) : rdU32(bytes, 24);
        return rep;
    }

    rep.format = "Unknown";
    rep.error = "Unrecognized binary format (expected PE/MZ or ELF).";
    return rep;
}

std::vector<BinarySymbolInfo> SymbolInspector::parseNmSymbols(const std::string& nmOutput,
                                                              std::size_t maxCount) {
    std::vector<BinarySymbolInfo> out;
    std::istringstream iss(nmOutput);
    std::string line;
    while (std::getline(iss, line) && out.size() < maxCount) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() < 4) continue;
        std::istringstream ls(line);
        std::string a, b, c;
        if (!(ls >> a >> b)) continue;
        std::uint64_t addr = 0;
        std::string symName;
        if (ls >> c) {
            try { addr = std::stoull(a, nullptr, 16); } catch (...) {}
            symName = c;
            // Include rest of line for C++ demangled names with spaces
            std::string rest;
            std::getline(ls, rest);
            symName += rest;
        } else {
            symName = b;
        }
        if (symName.empty()) continue;
        out.push_back({"symbol", "", symName, addr});
    }
    return out;
}

BinaryInspectionReport SymbolInspector::inspectFile(const std::filesystem::path& filePath,
                                                    const std::string& llvmNmExe,
                                                    zd::resolver::OperationCoordinator& coordinator,
                                                    zd::events::EventHub* pulse) const {
    BinaryInspectionReport rep;
    rep.path = filePath.string();
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) { rep.error = "Symbol Inspector busy."; return rep; }

    std::ifstream in(filePath, std::ios::binary | std::ios::ate);
    if (!in) {
        coordinator.release(lease);
        rep.error = "Could not open file: " + filePath.string();
        return rep;
    }
    const std::streamsize totalSz = in.tellg();
    if (totalSz < 0) {
        coordinator.release(lease);
        rep.error = "Could not determine size of file: " + filePath.string();
        return rep;
    }
    in.seekg(0, std::ios::beg);
    const std::size_t readSz = static_cast<std::size_t>(std::min<std::streamsize>(totalSz, 2 * 1024 * 1024));
    std::vector<std::uint8_t> buf(readSz);
    if (readSz > 0) in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(readSz));

    rep = parseBinaryBytes(buf, filePath.string());
    rep.fileSize = static_cast<std::uint64_t>(totalSz);

    if (rep.ok && !llvmNmExe.empty()) {
        const auto nm = detail::runCliQuiet({}, llvmNmExe, {"--demangle", "--defined-only", filePath.string()}, 8000);
        if (nm.started && nm.exitCode == 0 && !nm.stdoutText.empty()) {
            auto syms = parseNmSymbols(nm.stdoutText, 200);
            rep.symbols.insert(rep.symbols.end(), syms.begin(), syms.end());
        }
    }
    coordinator.release(lease);

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.symbols";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = rep.ok ? zd::events::EventSeverity::Info : zd::events::EventSeverity::Warning;
        ev.code = rep.ok ? "BINARY_INSPECTED" : "BINARY_INSPECT_FAILED";
        ev.title = rep.ok
            ? ("Inspected " + filePath.filename().string() + " (" + rep.format + " " + rep.architecture + ")")
            : rep.error;
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return rep;
}

} // namespace zd::extensions
