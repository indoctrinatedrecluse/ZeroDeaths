// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/profiler_flame.hpp"

#include "json.hpp"

#include <algorithm>
#include <fstream>
#include <map>
#include <sstream>

namespace zd::extensions {

namespace {

using json = nlohmann::json;

void emitFlameEvent(zd::events::EventHub* pulse,
                    zd::events::EventSeverity sev,
                    const std::string& code,
                    const std::string& title,
                    const std::string& msg,
                    const std::string& dedupKey = {}) {
    if (!pulse) return;
    zd::events::PulseEvent ev;
    ev.source = "ext.profiler_flame";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = sev;
    ev.code = code;
    ev.title = title;
    ev.message = msg;
    ev.dedupKey = dedupKey;
    ev.actions = {"inspect_extensions"};
    pulse->publish(std::move(ev));
}

void computeDepthsAndHotspots(FlameReport& rep) {
    if (rep.spans.empty()) return;
    std::sort(rep.spans.begin(), rep.spans.end(), [](const TraceSpan& a, const TraceSpan& b) {
        if (a.startUs != b.startUs) return a.startUs < b.startUs;
        return a.durationUs > b.durationUs;
    });

    rep.minStartUs = rep.spans.front().startUs;
    rep.maxEndUs = rep.minStartUs;
    rep.maxDepth = 0;

    // Assign nesting depth when spans overlap on the same thread (unless explicitly provided)
    std::vector<double> stackEnds;
    for (auto& s : rep.spans) {
        const double endUs = s.startUs + std::max(0.0, s.durationUs);
        rep.maxEndUs = std::max(rep.maxEndUs, endUs);
        if (s.depth == 0) {
            while (!stackEnds.empty() && stackEnds.back() <= s.startUs) {
                stackEnds.pop_back();
            }
            s.depth = static_cast<int>(stackEnds.size());
            stackEnds.push_back(endUs);
        }
        rep.maxDepth = std::max(rep.maxDepth, s.depth);
    }

    // Approximate self time by subtracting direct child durations
    for (std::size_t i = 0; i < rep.spans.size(); ++i) {
        double childSum = 0.0;
        const double pEnd = rep.spans[i].startUs + rep.spans[i].durationUs;
        for (std::size_t j = i + 1; j < rep.spans.size(); ++j) {
            if (rep.spans[j].startUs >= pEnd) break;
            if (rep.spans[j].depth == rep.spans[i].depth + 1) {
                childSum += rep.spans[j].durationUs;
            }
        }
        rep.spans[i].selfUs = std::max(0.0, rep.spans[i].durationUs - childSum);
    }

    std::map<std::string, HotspotRow> hot;
    for (const auto& s : rep.spans) {
        auto& h = hot[s.name];
        h.name = s.name;
        h.callCount++;
        h.totalUs += s.durationUs;
        h.selfUs += s.selfUs;
        h.maxUs = std::max(h.maxUs, s.durationUs);
    }
    rep.hotspots.clear();
    for (auto& [_, h] : hot) rep.hotspots.push_back(std::move(h));
    std::sort(rep.hotspots.begin(), rep.hotspots.end(), [](const HotspotRow& a, const HotspotRow& b) {
        return a.selfUs > b.selfUs;
    });
}

} // namespace

void ProfilerFlameViewer::registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Trace & Flamegraph Viewer";
    m.version = "1.0.0";
    m.kind = ExtensionKind::Analyzer;
    m.capabilities = {"ui.canvas", "perf.trace", "workspace.read", "workspace.write"};
    m.provides = {"ui.flamegraph", "perf.trace_viewer"};
    m.ownsTargets = {"profiler_flame_panel"};
    m.priority = 60;
    m.state = LifecycleState::Enabled;
    extMgr.upsertManifest(std::move(m));

    emitFlameEvent(pulse, zd::events::EventSeverity::Info, "FLAMEGRAPH_READY",
                   "Trace & Flamegraph Viewer loaded",
                   "Supports Chrome Trace JSON, Clang -ftime-trace, and CSV span profiles.",
                   "ext.profiler_flame.ready");
}

FlameReport ProfilerFlameViewer::parseTraceText(const std::string& text) {
    FlameReport rep;
    if (text.empty()) return rep;

    // Try JSON first (Chrome Trace Event / Clang -ftime-trace)
    json doc = json::parse(text, nullptr, false);
    if (!doc.is_discarded()) {
        const json* arr = nullptr;
        if (doc.is_array()) arr = &doc;
        else if (doc.is_object() && doc.contains("traceEvents") && doc["traceEvents"].is_array()) {
            arr = &doc["traceEvents"];
        }
        if (arr) {
            for (const auto& ev : *arr) {
                if (!ev.is_object()) continue;
                const std::string ph = ev.value("ph", std::string{"X"});
                if (ph != "X") continue;
                TraceSpan s;
                s.name = ev.value("name", std::string{"unnamed"});
                s.category = ev.value("cat", std::string{});
                s.startUs = ev.value("ts", 0.0);
                s.durationUs = ev.value("dur", 0.0);
                s.tid = ev.value("tid", 0);
                if (s.durationUs > 0.0) rep.spans.push_back(std::move(s));
            }
            computeDepthsAndHotspots(rep);
            return rep;
        }
    }

    // Fallback: CSV lines (`name,start_us,dur_us[,depth]`)
    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line.front() == '#') continue;
        std::vector<std::string> cols;
        std::stringstream ls(line);
        std::string tok;
        while (std::getline(ls, tok, ',')) cols.push_back(tok);
        if (cols.size() < 3) continue;
        try {
            TraceSpan s;
            s.name = cols[0];
            s.startUs = std::stod(cols[1]);
            s.durationUs = std::stod(cols[2]);
            if (cols.size() >= 4) s.depth = std::stoi(cols[3]);
            if (s.durationUs > 0.0) rep.spans.push_back(std::move(s));
        } catch (...) {
            // Skip header row
        }
    }
    computeDepthsAndHotspots(rep);
    return rep;
}

FlameReport ProfilerFlameViewer::loadTraceFile(const std::filesystem::path& path,
                                               zd::resolver::OperationCoordinator& coordinator,
                                               zd::events::EventHub* pulse) const {
    const auto lease = coordinator.tryAcquire("ext:profiler_flame:read", kExtensionId,
                                              zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return {};
    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss;
    if (in) ss << in.rdbuf();
    coordinator.release(lease);

    auto rep = parseTraceText(ss.str());
    emitFlameEvent(pulse, zd::events::EventSeverity::Success, "FLAMEGRAPH_LOADED",
                   "Loaded trace profile",
                   std::to_string(rep.spans.size()) + " span(s), " +
                       std::to_string(rep.hotspots.size()) + " unique hotspot(s).");
    return rep;
}

bool ProfilerFlameViewer::exportHotspotsCsv(const std::filesystem::path& outPath,
                                            const FlameReport& report,
                                            zd::preservation::PreservationService& preservation,
                                            zd::resolver::OperationCoordinator& coordinator,
                                            zd::events::EventHub* pulse,
                                            std::string* errorOut) const {
    const auto lease = coordinator.tryAcquire("ext:profiler_flame:export", kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Hotspot export lease busy.";
        return false;
    }
    std::ostringstream ss;
    ss << "name,calls,total_us,self_us,max_us\n";
    for (const auto& h : report.hotspots) {
        ss << '"' << h.name << "\"," << h.callCount << ',' << h.totalUs << ',' << h.selfUs << ',' << h.maxUs << '\n';
    }
    const auto res = preservation.atomicSave(outPath, ss.str(), "flamegraph_hotspots_csv");
    coordinator.release(lease);
    if (!res.ok) {
        if (errorOut) *errorOut = res.error;
        return false;
    }
    emitFlameEvent(pulse, zd::events::EventSeverity::Success, "FLAMEGRAPH_EXPORT_OK",
                   "Exported hotspot CSV", outPath.generic_string() + " saved atomically via WAL.");
    return true;
}

} // namespace zd::extensions
