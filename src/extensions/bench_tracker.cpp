// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/bench_tracker.hpp"

#include "json.hpp"

#include <algorithm>
#include <ctime>
#include <fstream>
#include <map>
#include <sstream>

namespace zd::extensions {

namespace {

std::string nowIso() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    char buf[32]{};
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

} // namespace

void BenchTracker::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Build Time & Benchmark Regression Tracker";
    m.version = "1.0.0";
    m.kind = ExtensionKind::Analyzer;
    m.capabilities = {"workspace.read", "workspace.write"};
    m.provides = {"cpp.perf_diff"};
    m.ownsTargets = {"bench_tracker_panel"};
    m.priority = 51;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.bench_tracker";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "BENCH_TRACKER_READY";
        ev.title = "Benchmark & Build Tracker loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

void BenchTracker::recordSample(const std::string& name,
                                const std::string& kind,
                                double valueMs,
                                zd::events::EventHub* pulse) {
    if (name.empty() || valueMs < 0.0) return;
    samples_.push_back({name, kind.empty() ? "build" : kind, valueMs, nowIso()});
    if (samples_.size() > 500) {
        samples_.erase(samples_.begin(), samples_.begin() + static_cast<std::ptrdiff_t>(samples_.size() - 500));
    }
    if (pulse) {
        const auto deltas = computeDeltas(10.0);
        for (const auto& d : deltas) {
            if (d.name == name && d.regressed && d.history.size() >= 2) {
                zd::events::PulseEvent ev;
                ev.source = "ext.bench_tracker";
                ev.category = zd::events::EventCategory::Extension;
                ev.severity = zd::events::EventSeverity::Warning;
                ev.code = "PERF_REGRESSION";
                ev.title = "Perf regression: " + name + " (+" +
                           std::to_string(static_cast<int>(d.deltaPct)) + "%)";
                ev.actions = {"inspect_extensions"};
                pulse->publish(std::move(ev));
                break;
            }
        }
    }
}

std::size_t BenchTracker::importGoogleBenchmarkJson(const std::string& jsonText,
                                                    zd::events::EventHub* pulse) {
    nlohmann::json root;
    try {
        root = nlohmann::json::parse(jsonText);
    } catch (...) {
        return 0;
    }
    if (!root.contains("benchmarks") || !root["benchmarks"].is_array()) return 0;
    std::size_t count = 0;
    for (const auto& b : root["benchmarks"]) {
        try {
            if (!b.is_object()) continue;
            const std::string name = (b.contains("name") && b["name"].is_string())
                                         ? b["name"].get<std::string>() : std::string{};
            const double realTime = (b.contains("real_time") && b["real_time"].is_number())
                                        ? b["real_time"].get<double>() : -1.0;
            const std::string unit = (b.contains("time_unit") && b["time_unit"].is_string())
                                         ? b["time_unit"].get<std::string>() : std::string{"ns"};
            if (name.empty() || realTime < 0.0) continue;
            double ms = realTime;
            if (unit == "ns") ms = realTime / 1e6;
            else if (unit == "us") ms = realTime / 1e3;
            else if (unit == "s") ms = realTime * 1e3;
            recordSample(name, "benchmark", ms, pulse);
            ++count;
        } catch (...) {
            continue;
        }
    }
    return count;
}

std::vector<BenchDelta> BenchTracker::computeDeltas(double regressionThresholdPct) const {
    std::map<std::string, BenchDelta> grouped;
    for (const auto& s : samples_) {
        auto& d = grouped[s.name];
        if (d.name.empty()) {
            d.name = s.name;
            d.kind = s.kind;
            d.baselineMs = s.valueMs;
        }
        d.latestMs = s.valueMs;
        d.history.push_back(s.valueMs);
    }
    std::vector<BenchDelta> out;
    out.reserve(grouped.size());
    for (auto& [_, d] : grouped) {
        if (d.baselineMs > 0.0001 && d.history.size() >= 2) {
            d.deltaPct = ((d.latestMs - d.baselineMs) / d.baselineMs) * 100.0;
            d.regressed = (d.deltaPct > regressionThresholdPct);
        }
        out.push_back(std::move(d));
    }
    std::sort(out.begin(), out.end(), [](const BenchDelta& a, const BenchDelta& b) {
        return a.deltaPct > b.deltaPct;
    });
    return out;
}

void BenchTracker::clear() {
    samples_.clear();
}

std::string BenchTracker::toJson(const std::vector<BenchSample>& items) {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& s : items) {
        arr.push_back({{"name", s.name}, {"kind", s.kind}, {"valueMs", s.valueMs}, {"timestamp", s.timestamp}});
    }
    return arr.dump(2);
}

bool BenchTracker::fromJson(const std::string& jsonText, std::vector<BenchSample>& out) {
    out.clear();
    nlohmann::json arr;
    try {
        arr = nlohmann::json::parse(jsonText);
    } catch (...) {
        return false;
    }
    if (!arr.is_array()) return false;
    for (const auto& j : arr) {
        if (!j.is_object()) continue;
        out.push_back({
            j.value("name", std::string{}),
            j.value("kind", std::string{"build"}),
            j.value("valueMs", 0.0),
            j.value("timestamp", std::string{}),
        });
    }
    return true;
}

bool BenchTracker::loadFromFile(const std::filesystem::path& filePath, zd::events::EventHub* /*pulse*/) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    std::vector<BenchSample> loaded;
    if (!fromJson(ss.str(), loaded)) return false;
    samples_ = std::move(loaded);
    return true;
}

bool BenchTracker::saveToFile(const std::filesystem::path& filePath,
                              zd::preservation::PreservationService& preservation,
                              zd::resolver::OperationCoordinator& coordinator,
                              zd::events::EventHub& pulse,
                              std::string* errorOut) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Bench tracker store busy.";
        return false;
    }
    const auto res = preservation.atomicSave(filePath, toJson(samples_), "bench-tracker-save");
    coordinator.release(lease);
    if (!res.ok) {
        if (errorOut) *errorOut = res.error;
        return false;
    }
    zd::events::PulseEvent ev;
    ev.source = "ext.bench_tracker";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = zd::events::EventSeverity::Info;
    ev.code = "BENCH_HISTORY_SAVED";
    ev.title = "Saved benchmark history (" + std::to_string(samples_.size()) + " samples)";
    ev.actions = {"inspect_extensions"};
    pulse.publish(std::move(ev));
    return true;
}

} // namespace zd::extensions
