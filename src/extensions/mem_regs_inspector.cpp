// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/mem_regs_inspector.hpp"

#include "json.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <regex>
#include <sstream>
#include <unordered_map>

namespace zd::extensions {

namespace {

using json = nlohmann::json;

void emitMemRegsEvent(zd::events::EventHub* pulse,
                      zd::events::EventSeverity sev,
                      const std::string& code,
                      const std::string& title,
                      const std::string& msg,
                      const std::string& dedupKey = {}) {
    if (!pulse) return;
    zd::events::PulseEvent ev;
    ev.source = "ext.mem_regs";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = sev;
    ev.code = code;
    ev.title = title;
    ev.message = msg;
    ev.dedupKey = dedupKey;
    ev.actions = {"inspect_extensions"};
    pulse->publish(std::move(ev));
}

int hexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

std::string stripQuotesAndPrefix(std::string s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '"')) s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '"' || s.back() == '\r')) s.pop_back();
    if (s.rfind("0x", 0) == 0 || s.rfind("0X", 0) == 0) s = s.substr(2);
    return s;
}

} // namespace

void MemRegsInspector::registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Interactive Memory & Register Inspector";
    m.version = "1.0.0";
    m.kind = ExtensionKind::Debugger;
    m.capabilities = {"debug.read", "memory.inspect", "workspace.write"};
    m.requiresExtensions = {
        {"zd.debug.lldb", "", true, true},
    };
    m.provides = {"debug.memory", "debug.registers"};
    m.ownsTargets = {"mem_regs_panel"};
    m.priority = 64;
    m.state = LifecycleState::Enabled;
    extMgr.upsertManifest(std::move(m));

    emitMemRegsEvent(pulse,
                     zd::events::EventSeverity::Info,
                     "MEM_REGS_READY",
                     "Memory & Register Inspector loaded",
                     "Ready to inspect hex memory dumps, diff CPU registers, and pin debug watches.",
                     "ext.mem_regs.ready");
}

std::vector<std::uint8_t> MemRegsInspector::parseHexDumpBytes(const std::string& rawDump,
                                                              std::uint64_t* outBaseAddress) {
    std::vector<std::uint8_t> bytes;
    if (outBaseAddress) *outBaseAddress = 0;
    bool gotBase = false;

    std::istringstream iss(rawDump);
    std::string line;
    while (std::getline(iss, line)) {
        // Strip surrounding quotes produced by some DAP string responses
        if (!line.empty() && line.front() == '"') line.erase(line.begin());
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && line.back() == '"') line.pop_back();

        // Replace literal escaped "\n" sequences if present in one-line DAP output
        std::string payload = line;
        const auto colon = payload.find(':');
        if (colon != std::string::npos) {
            const std::string addrPart = stripQuotesAndPrefix(payload.substr(0, colon));
            if (!gotBase && !addrPart.empty()) {
                bool allHex = true;
                for (char c : addrPart) {
                    if (hexVal(c) < 0) {
                        allHex = false;
                        break;
                    }
                }
                if (allHex) {
                    try {
                        if (outBaseAddress) *outBaseAddress = std::stoull(addrPart, nullptr, 16);
                        gotBase = true;
                    } catch (...) {
                    }
                }
            }
            payload = payload.substr(colon + 1);
        }

        // Stop before optional ASCII trailer column (e.g. `  |...abc...|` or `  ....abc`)
        std::istringstream tokStream(payload);
        std::string tok;
        while (tokStream >> tok) {
            if (!tok.empty() && (tok.front() == '|' || tok.front() == ';')) break;
            if (tok.rfind("0x", 0) == 0 || tok.rfind("0X", 0) == 0) {
                tok = tok.substr(2);
            }
            if (tok.empty() || tok.size() > 2) {
                // Non-byte token after bytes likely marks start of ASCII column
                if (!bytes.empty()) break;
                continue;
            }
            int v = 0;
            bool ok = true;
            for (char c : tok) {
                const int d = hexVal(c);
                if (d < 0) {
                    ok = false;
                    break;
                }
                v = (v << 4) | d;
            }
            if (!ok) {
                if (!bytes.empty()) break;
                continue;
            }
            bytes.push_back(static_cast<std::uint8_t>(v & 0xFF));
        }
    }
    return bytes;
}

std::vector<RegisterSnapshot> MemRegsInspector::parseRegisters(
    const std::string& rawRegs,
    const std::vector<RegisterSnapshot>& previous) {
    std::unordered_map<std::string, std::string> prevMap;
    for (const auto& r : previous) {
        prevMap[r.name] = r.valueHex;
    }

    static const std::regex kEqRe(R"re(^\s*([A-Za-z_][A-Za-z0-9_]*)\s*=\s*(0[xX][0-9A-Fa-f]+|\-?[0-9]+))re");
    static const std::regex kWsRe(R"re(^\s*([A-Za-z_][A-Za-z0-9_]*)\s+(0[xX][0-9A-Fa-f]+))re");

    std::vector<RegisterSnapshot> out;
    std::istringstream iss(rawRegs);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        // Skip section headers like "General Purpose Registers:"
        if (line.find(':') != std::string::npos && line.find('=') == std::string::npos &&
            line.find("0x") == std::string::npos) {
            continue;
        }
        std::smatch m;
        if (std::regex_search(line, m, kEqRe) || std::regex_search(line, m, kWsRe)) {
            RegisterSnapshot snap;
            snap.name = m[1].str();
            snap.valueHex = m[2].str();
            auto it = prevMap.find(snap.name);
            snap.changed = (it != prevMap.end() && it->second != snap.valueHex);
            out.push_back(std::move(snap));
        }
    }
    return out;
}

std::vector<bool> MemRegsInspector::diffBytes(const std::vector<std::uint8_t>& prev,
                                              const std::vector<std::uint8_t>& curr) {
    std::vector<bool> diff(curr.size(), false);
    if (prev.empty()) return diff;
    const std::size_t n = std::min(prev.size(), curr.size());
    for (std::size_t i = 0; i < n; ++i) {
        diff[i] = (prev[i] != curr[i]);
    }
    for (std::size_t i = n; i < curr.size(); ++i) {
        diff[i] = true;
    }
    return diff;
}

DecodedScalarView MemRegsInspector::decodeAt(const std::vector<std::uint8_t>& bytes, std::size_t offset) {
    DecodedScalarView out;
    if (offset >= bytes.size()) return out;

    auto readLE = [&](std::size_t width) -> std::uint64_t {
        std::uint64_t v = 0;
        const std::size_t avail = std::min(width, bytes.size() - offset);
        for (std::size_t i = 0; i < avail; ++i) {
            v |= (static_cast<std::uint64_t>(bytes[offset + i]) << (i * 8));
        }
        return v;
    };

    out.u8 = bytes[offset];
    out.u16 = static_cast<std::uint16_t>(readLE(2));
    out.u32 = static_cast<std::uint32_t>(readLE(4));
    out.i32 = static_cast<std::int32_t>(out.u32);
    out.u64 = readLE(8);
    if (bytes.size() - offset >= 4) {
        std::uint32_t bits = out.u32;
        std::memcpy(&out.f32, &bits, sizeof(float));
    }
    if (bytes.size() - offset >= 8) {
        std::uint64_t bits = out.u64;
        std::memcpy(&out.f64, &bits, sizeof(double));
    }
    return out;
}

void MemRegsInspector::addPin(MemoryWatchPin pin) {
    if (pin.exprOrAddress.empty()) return;
    if (pin.label.empty()) pin.label = pin.exprOrAddress;
    if (pin.byteCount == 0) pin.byteCount = 64;
    for (auto& existing : pins_) {
        if (existing.exprOrAddress == pin.exprOrAddress) {
            existing = std::move(pin);
            return;
        }
    }
    pins_.push_back(std::move(pin));
}

void MemRegsInspector::removePin(std::size_t index) {
    if (index < pins_.size()) {
        pins_.erase(pins_.begin() + static_cast<std::ptrdiff_t>(index));
    }
}

bool MemRegsInspector::savePins(const std::filesystem::path& path,
                                zd::preservation::PreservationService& preservation,
                                zd::resolver::OperationCoordinator& coordinator,
                                zd::events::EventHub* pulse,
                                std::string* errorOut) const {
    const auto lease = coordinator.tryAcquire("ext:mem_regs:pins", kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        const std::string msg = "Could not acquire write lease for memory watch pins.";
        if (errorOut) *errorOut = msg;
        emitMemRegsEvent(pulse, zd::events::EventSeverity::Warning, "MEM_REGS_LEASE_BUSY",
                         "Memory pins save deferred", msg);
        return false;
    }

    json arr = json::array();
    for (const auto& p : pins_) {
        arr.push_back({
            {"label", p.label},
            {"exprOrAddress", p.exprOrAddress},
            {"byteCount", p.byteCount},
        });
    }
    const auto res = preservation.atomicSave(path, arr.dump(2), "mem_regs_pins_save");
    coordinator.release(lease);

    if (!res.ok) {
        if (errorOut) *errorOut = res.error;
        emitMemRegsEvent(pulse, zd::events::EventSeverity::Error, "MEM_REGS_SAVE_FAILED",
                         "Failed to save memory watch pins", res.error);
        return false;
    }
    emitMemRegsEvent(pulse, zd::events::EventSeverity::Success, "MEM_REGS_PINS_SAVED",
                     "Saved memory watch pins",
                     std::to_string(pins_.size()) + " pin(s) saved atomically via WAL.");
    return true;
}

bool MemRegsInspector::loadPins(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    json doc = json::parse(ss.str(), nullptr, false);
    if (doc.is_discarded() || !doc.is_array()) return false;

    pins_.clear();
    try {
        for (const auto& item : doc) {
            if (!item.is_object()) continue;
            MemoryWatchPin p;
            p.label = (item.contains("label") && item["label"].is_string())
                          ? item["label"].get<std::string>() : std::string{};
            p.exprOrAddress = (item.contains("exprOrAddress") && item["exprOrAddress"].is_string())
                                  ? item["exprOrAddress"].get<std::string>() : std::string{};
            p.byteCount = (item.contains("byteCount") && item["byteCount"].is_number_unsigned())
                              ? item["byteCount"].get<std::size_t>()
                              : ((item.contains("byteCount") && item["byteCount"].is_number_integer() &&
                                  item["byteCount"].get<std::int64_t>() > 0)
                                     ? static_cast<std::size_t>(item["byteCount"].get<std::int64_t>())
                                     : std::size_t{64});
            if (!p.exprOrAddress.empty()) pins_.push_back(std::move(p));
        }
    } catch (...) {
        return false;
    }
    return true;
}

} // namespace zd::extensions
