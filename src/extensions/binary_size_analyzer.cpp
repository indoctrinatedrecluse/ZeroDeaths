// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/binary_size_analyzer.hpp"

#include <algorithm>
#include <cstdlib>
#include <sstream>

namespace zd::extensions {

void BinarySizeAnalyzer::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Binary Size & Symbol Map Analyzer";
    m.version = "1.0.0";
    m.kind = ExtensionKind::Analyzer;
    m.capabilities = {"file.read", "diagnostics.publish"};
    m.provides = {"cpp.bloat"};
    m.ownsTargets = {"binary_size_analyzer"};
    m.priority = 44;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.bloat";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "BLOAT_READY";
        ev.title = "Binary Size Analyzer loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

BloatReport BinarySizeAnalyzer::parseNmSizeSort(const std::string& raw,
                                                std::size_t topN,
                                                zd::events::EventHub* pulse) {
    BloatReport rep;
    std::vector<SymbolSizeEntry> all;
    std::istringstream iss(raw);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream ls(line);
        std::string sizeHex, symType;
        if (!(ls >> sizeHex >> symType)) continue;
        std::string name;
        std::getline(ls, name);
        while (!name.empty() && (name.front() == ' ' || name.front() == '\t')) name.erase(name.begin());
        if (name.empty()) continue;

        char* endPtr = nullptr;
        const unsigned long long sz = std::strtoull(sizeHex.c_str(), &endPtr, 16);
        if (endPtr == sizeHex.c_str()) continue;
        rep.totalBytes += static_cast<std::uint64_t>(sz);
        all.push_back({std::move(name), std::move(symType), static_cast<std::uint64_t>(sz)});
    }
    std::sort(all.begin(), all.end(), [](const SymbolSizeEntry& a, const SymbolSizeEntry& b) {
        return a.sizeBytes > b.sizeBytes;
    });
    if (all.size() > topN) all.resize(topN);
    rep.topSymbols = std::move(all);

    if (pulse && !rep.topSymbols.empty() && rep.topSymbols.front().sizeBytes > 65536) {
        zd::events::PulseEvent ev;
        ev.source = "ext.bloat";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Warning;
        ev.code = "BLOAT_LARGE_SYMBOL";
        ev.title = "Large symbol: " + rep.topSymbols.front().symbol + " (" +
                   std::to_string(rep.topSymbols.front().sizeBytes / 1024) + " KB)";
        ev.dedupKey = "ext.bloat.top";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return rep;
}

BloatReport BinarySizeAnalyzer::analyzeWithLease(const std::string& raw,
                                                 std::size_t topN,
                                                 zd::resolver::OperationCoordinator& coordinator,
                                                 zd::events::EventHub* pulse) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return {};
    auto rep = parseNmSizeSort(raw, topN, pulse);
    coordinator.release(lease);
    return rep;
}

} // namespace zd::extensions
