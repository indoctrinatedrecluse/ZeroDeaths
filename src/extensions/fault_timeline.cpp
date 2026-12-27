// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/fault_timeline.hpp"

#include "json.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <regex>
#include <sstream>

namespace zd::extensions {

namespace {

using json = nlohmann::json;

void emitFaultEvent(zd::events::EventHub* pulse,
                    zd::events::EventSeverity sev,
                    const std::string& code,
                    const std::string& title,
                    const std::string& msg,
                    const std::string& file = {},
                    int line = 0,
                    const std::string& dedupKey = {}) {
    if (!pulse) return;
    zd::events::PulseEvent ev;
    ev.source = "ext.fault_timeline";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = sev;
    ev.code = code;
    ev.title = title;
    ev.message = msg;
    ev.resourceFile = file;
    ev.resourceLine = line;
    ev.dedupKey = dedupKey;
    ev.actions = {"inspect_extensions"};
    pulse->publish(std::move(ev));
}

std::string toLowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

void extractFirstFileLine(const std::string& text, std::string& outFile, int& outLine) {
    // Matches `/path/file.cpp:42`, `C:\dir\file.cpp:42:7`, `src/foo.hpp(123)`
    static const std::regex kWinLocRe(R"re(([A-Za-z]:[\\/][^:\r\n"']+?\.(?:cpp|cc|cxx|c|hpp|hh|hxx|h)):(\d+))re");
    static const std::regex kPosixLocRe(R"re(([A-Za-z0-9_./\\-]+\.(?:cpp|cc|cxx|c|hpp|hh|hxx|h)):(\d+))re");
    static const std::regex kMsvcParenRe(R"re(([A-Za-z0-9_./\\:-]+\.(?:cpp|cc|cxx|c|hpp|hh|hxx|h))\((\d+)\))re");

    std::smatch m;
    if (std::regex_search(text, m, kWinLocRe) ||
        std::regex_search(text, m, kPosixLocRe) ||
        std::regex_search(text, m, kMsvcParenRe)) {
        outFile = m[1].str();
        try {
            outLine = std::stoi(m[2].str());
        } catch (...) {
            outLine = 0;
        }
    }
}

std::string makeSignature(const std::string& kind, const std::string& file, int line, const std::string& summary) {
    if (!file.empty()) {
        return kind + "|" + file + ":" + std::to_string(line);
    }
    return kind + "|" + summary.substr(0, 64);
}

std::string trimLine(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t')) {
        s.pop_back();
    }
    std::size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    return s.substr(i);
}

} // namespace

void FaultTimeline::registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Fault Timeline & Self-Heal Fixer";
    m.version = "1.0.0";
    m.kind = ExtensionKind::Analyzer;
    m.capabilities = {"diagnostics.read", "ai.missions.launch", "workspace.write"};
    m.requiresExtensions = {
        {"zd.ai.missions", "", true, true},
    };
    m.provides = {"quality.fault_timeline", "debug.crash_classifier"};
    m.ownsTargets = {"fault_timeline_panel"};
    m.priority = 59;
    m.state = LifecycleState::Enabled;
    extMgr.upsertManifest(std::move(m));

    emitFaultEvent(pulse,
                   zd::events::EventSeverity::Info,
                   "FAULT_TIMELINE_READY",
                   "Fault Timeline & Self-Heal Fixer loaded",
                   "Classifies ASan, UBSan, TSan, MSan, SEH, and LLDB crash traces and launches fix missions.",
                   {}, 0, "ext.fault_timeline.ready");
}

std::vector<FaultRecord> FaultTimeline::parseAndClassify(const std::string& logText) {
    std::vector<FaultRecord> out;
    if (logText.empty()) return out;

    // Split on sanitizer/crash headers if multiple faults appear in one log
    std::vector<std::string> chunks;
    std::istringstream iss(logText);
    std::string line;
    std::string current;
    auto isHeader = [](const std::string& l) {
        return l.find("ERROR: AddressSanitizer:") != std::string::npos ||
               l.find("ERROR: LeakSanitizer:") != std::string::npos ||
               l.find("WARNING: ThreadSanitizer:") != std::string::npos ||
               l.find("ERROR: MemorySanitizer:") != std::string::npos ||
               l.find("runtime error:") != std::string::npos ||
               l.find("STATUS_ACCESS_VIOLATION") != std::string::npos ||
               l.find("EXC_BAD_ACCESS") != std::string::npos ||
               l.find("Segmentation fault") != std::string::npos ||
               l.find("SIGSEGV") != std::string::npos ||
               l.find("SIGABRT") != std::string::npos;
    };

    while (std::getline(iss, line)) {
        if (isHeader(line) && !current.empty()) {
            chunks.push_back(current);
            current.clear();
        }
        current += line;
        current.push_back('\n');
    }
    if (!current.empty()) chunks.push_back(current);

    for (const auto& chunk : chunks) {
        const std::string low = toLowerCopy(chunk);
        FaultRecord rec;

        if (low.find("heap-use-after-free") != std::string::npos ||
            low.find("stack-use-after-return") != std::string::npos ||
            low.find("stack-use-after-scope") != std::string::npos ||
            low.find("use-after-free") != std::string::npos) {
            rec.kind = "use-after-free";
            rec.severity = "critical";
        } else if (low.find("heap-buffer-overflow") != std::string::npos ||
                   low.find("stack-buffer-overflow") != std::string::npos ||
                   low.find("global-buffer-overflow") != std::string::npos ||
                   low.find("buffer-overflow") != std::string::npos) {
            rec.kind = "buffer-overflow";
            rec.severity = "critical";
        } else if (low.find("data race") != std::string::npos ||
                   low.find("threadsanitizer") != std::string::npos) {
            rec.kind = "data-race";
            rec.severity = "critical";
        } else if (low.find("null pointer") != std::string::npos ||
                   low.find("segv on unknown address 0x00000000") != std::string::npos ||
                   low.find("status_access_violation") != std::string::npos ||
                   low.find("null-deref") != std::string::npos) {
            rec.kind = "null-deref";
            rec.severity = "critical";
        } else if (low.find("runtime error:") != std::string::npos ||
                   low.find("undefinedbehavior") != std::string::npos ||
                   low.find("memorysanitizer") != std::string::npos ||
                   low.find("uninitialized value") != std::string::npos) {
            rec.kind = "ub";
            rec.severity = "error";
        } else if (low.find("leaksanitizer") != std::string::npos ||
                   low.find("detected memory leaks") != std::string::npos) {
            rec.kind = "leak";
            rec.severity = "warning";
        } else if (low.find("sigsegv") != std::string::npos ||
                   low.find("sigabrt") != std::string::npos ||
                   low.find("segmentation fault") != std::string::npos ||
                   low.find("exc_bad_access") != std::string::npos ||
                   low.find("addresssanitizer") != std::string::npos ||
                   low.find("fatal") != std::string::npos) {
            rec.kind = "crash";
            rec.severity = "critical";
        } else {
            continue;
        }

        // First meaningful line as summary
        std::istringstream css(chunk);
        std::string cline;
        while (std::getline(css, cline)) {
            const std::string t = trimLine(cline);
            if (!t.empty()) {
                rec.summary = t.substr(0, 180);
                break;
            }
        }
        extractFirstFileLine(chunk, rec.file, rec.line);
        rec.rawTrace = chunk.size() > 4096 ? chunk.substr(0, 4096) : chunk;
        rec.signature = makeSignature(rec.kind, rec.file, rec.line, rec.summary);
        rec.occurrences = 1;
        out.push_back(std::move(rec));
    }
    return out;
}

void FaultTimeline::ingest(const FaultRecord& rec, zd::events::EventHub* pulse) {
    for (auto& existing : records_) {
        if (existing.signature == rec.signature) {
            existing.occurrences += std::max(1, rec.occurrences);
            if (!rec.rawTrace.empty()) existing.rawTrace = rec.rawTrace;
            emitFaultEvent(pulse,
                           rec.severity == "warning" ? zd::events::EventSeverity::Warning
                                                     : zd::events::EventSeverity::Error,
                           "FAULT_RECURRENCE",
                           "Recurring fault: " + existing.kind,
                           existing.summary + " (x" + std::to_string(existing.occurrences) + ")",
                           existing.file, existing.line, "fault." + existing.signature);
            return;
        }
    }
    records_.insert(records_.begin(), rec);
    emitFaultEvent(pulse,
                   rec.severity == "critical" ? zd::events::EventSeverity::Critical
                   : rec.severity == "warning" ? zd::events::EventSeverity::Warning
                                               : zd::events::EventSeverity::Error,
                   "FAULT_CLASSIFIED",
                   "Classified " + rec.kind,
                   rec.summary,
                   rec.file, rec.line, "fault." + rec.signature);
}

void FaultTimeline::clear() {
    records_.clear();
}

std::string FaultTimeline::buildFixMissionPrompt(const FaultRecord& rec) {
    std::ostringstream ss;
    ss << "Diagnose and fix this " << rec.kind << " (" << rec.severity << ") fault with a minimal, safe patch "
       << "and verify with build + tests.\n\n";
    ss << "Summary: " << rec.summary << "\n";
    if (!rec.file.empty()) {
        ss << "Primary Location: " << rec.file;
        if (rec.line > 0) ss << ":" << rec.line;
        ss << "\n";
    }
    ss << "Occurrences: " << rec.occurrences << "\n";
    if (!rec.rawTrace.empty()) {
        ss << "\nTrace:\n" << rec.rawTrace.substr(0, 2000) << "\n";
    }
    return ss.str();
}

bool FaultTimeline::saveToFile(const std::filesystem::path& path,
                               zd::preservation::PreservationService& preservation,
                               zd::resolver::OperationCoordinator& coordinator,
                               zd::events::EventHub* pulse,
                               std::string* errorOut) const {
    const auto lease = coordinator.tryAcquire("ext:fault_timeline:store", kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        const std::string msg = "Fault timeline store is locked by another operation.";
        if (errorOut) *errorOut = msg;
        emitFaultEvent(pulse, zd::events::EventSeverity::Warning, "FAULT_SAVE_LEASE_BUSY",
                       "Fault timeline save deferred", msg);
        return false;
    }

    json arr = json::array();
    for (const auto& r : records_) {
        arr.push_back({
            {"signature", r.signature},
            {"kind", r.kind},
            {"severity", r.severity},
            {"summary", r.summary},
            {"file", r.file},
            {"line", r.line},
            {"rawTrace", r.rawTrace},
            {"occurrences", r.occurrences},
        });
    }
    const auto res = preservation.atomicSave(path, arr.dump(2), "fault_timeline_save");
    coordinator.release(lease);

    if (!res.ok) {
        if (errorOut) *errorOut = res.error;
        emitFaultEvent(pulse, zd::events::EventSeverity::Error, "FAULT_SAVE_FAILED",
                       "Failed to save fault timeline", res.error);
        return false;
    }
    return true;
}

bool FaultTimeline::loadFromFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    json doc = json::parse(ss.str(), nullptr, false);
    if (doc.is_discarded() || !doc.is_array()) return false;

    records_.clear();
    auto jstr = [](const json& j, const char* k, const std::string& d = {}) {
        return (j.contains(k) && j[k].is_string()) ? j[k].get<std::string>() : d;
    };
    auto jint = [](const json& j, const char* k, int d) {
        return (j.contains(k) && j[k].is_number_integer()) ? j[k].get<int>() : d;
    };
    try {
        for (const auto& item : doc) {
            if (!item.is_object()) continue;
            FaultRecord r;
            r.signature = jstr(item, "signature");
            r.kind = jstr(item, "kind", "crash");
            r.severity = jstr(item, "severity", "error");
            r.summary = jstr(item, "summary");
            r.file = jstr(item, "file");
            r.line = jint(item, "line", 0);
            r.rawTrace = jstr(item, "rawTrace");
            r.occurrences = jint(item, "occurrences", 1);
            if (!r.signature.empty()) records_.push_back(std::move(r));
        }
    } catch (...) {
        return false;
    }
    return true;
}

} // namespace zd::extensions
