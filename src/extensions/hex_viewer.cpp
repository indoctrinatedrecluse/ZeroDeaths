// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/hex_viewer.hpp"

#include <cstdio>
#include <fstream>
#include <sstream>

namespace zd::extensions {

void HexViewer::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Hex & Binary Inspector";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"file.read"};
    m.provides = {"ui.hexview"};
    m.ownsTargets = {"binary_viewer"};
    m.priority = 52;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.hexview";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "HEXVIEW_READY";
        ev.title = "Hex & Binary Inspector loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

std::string HexViewer::formatHexDump(const std::vector<std::uint8_t>& bytes,
                                     std::uint64_t baseOffset,
                                     std::size_t bytesPerRow) {
    if (bytesPerRow == 0) bytesPerRow = 16;
    std::ostringstream oss;
    char hdr[32];
    for (std::size_t i = 0; i < bytes.size(); i += bytesPerRow) {
        std::snprintf(hdr, sizeof(hdr), "%08llX  ", static_cast<unsigned long long>(baseOffset + i));
        oss << hdr;
        for (std::size_t j = 0; j < bytesPerRow; ++j) {
            if (i + j < bytes.size()) {
                char hex[8];
                std::snprintf(hex, sizeof(hex), "%02X ", bytes[i + j]);
                oss << hex;
            } else {
                oss << "   ";
            }
            if (j == 7) oss << ' ';
        }
        oss << " |";
        for (std::size_t j = 0; j < bytesPerRow && i + j < bytes.size(); ++j) {
            const std::uint8_t b = bytes[i + j];
            oss << ((b >= 32 && b < 127) ? static_cast<char>(b) : '.');
        }
        oss << "|\n";
    }
    return oss.str();
}

std::vector<std::string> HexViewer::extractStrings(const std::vector<std::uint8_t>& bytes,
                                                   std::size_t minLen,
                                                   std::size_t maxCount) {
    std::vector<std::string> out;
    std::string cur;
    for (std::uint8_t b : bytes) {
        if (b >= 32 && b < 127) {
            cur.push_back(static_cast<char>(b));
        } else {
            if (cur.size() >= minLen) {
                out.push_back(cur);
                if (out.size() >= maxCount) return out;
            }
            cur.clear();
        }
    }
    if (cur.size() >= minLen && out.size() < maxCount) out.push_back(cur);
    return out;
}

HexPage HexViewer::readPage(const std::filesystem::path& filePath,
                            std::uint64_t offset,
                            std::size_t maxBytes,
                            zd::resolver::OperationCoordinator& coordinator,
                            zd::events::EventHub* pulse) const {
    HexPage page;
    page.file = filePath.string();
    page.offset = offset;
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) {
        page.error = "Hex inspector busy (resource leased)";
        return page;
    }

    std::error_code ec;
    if (!std::filesystem::is_regular_file(filePath, ec)) {
        coordinator.release(lease);
        page.error = "File not found: " + page.file;
        return page;
    }
    page.fileSize = std::filesystem::file_size(filePath, ec);
    if (offset >= page.fileSize && page.fileSize > 0) {
        offset = 0;
        page.offset = 0;
    }

    std::ifstream in(filePath, std::ios::binary);
    if (!in) {
        coordinator.release(lease);
        page.error = "Cannot open file for binary read";
        return page;
    }
    in.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    page.bytes.resize(maxBytes);
    in.read(reinterpret_cast<char*>(page.bytes.data()), static_cast<std::streamsize>(maxBytes));
    page.bytes.resize(static_cast<std::size_t>(in.gcount()));
    coordinator.release(lease);

    page.formatted = formatHexDump(page.bytes, page.offset, 16);
    page.asciiStrings = extractStrings(page.bytes, 4, 48);

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.hexview";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "HEXVIEW_OPENED";
        ev.title = "Inspected " + filePath.filename().string() + " (" + std::to_string(page.bytes.size()) + " B)";
        ev.dedupKey = "ext.hexview.open";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return page;
}

} // namespace zd::extensions
