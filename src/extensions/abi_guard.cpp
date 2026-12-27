// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/abi_guard.hpp"

#include "extensions/batch7_common.hpp"
#include "extensions/struct_layout.hpp"
#include "json.hpp"

#include <algorithm>
#include <map>
#include <regex>
#include <set>

namespace zd::extensions {

namespace {

using namespace batch7;
using json = nlohmann::json;

std::string structTypeKey(const AbiStructField& f) {
    return f.type + " " + f.name;
}

void addFinding(AbiComparison& cmp, AbiSeverity sev, const std::string& category,
                const std::string& subject, const std::string& detail,
                const std::string& file = {}, int line = 0) {
    cmp.findings.push_back({sev, category, subject, detail, file, line});
    if (sev == AbiSeverity::Breaking) ++cmp.breaking;
    else if (sev == AbiSeverity::Warning) ++cmp.warnings;
    else ++cmp.info;
}

json snapshotToJson(const AbiSnapshot& s) {
    json structs = json::array();
    for (const auto& st : s.structs) {
        json fields = json::array();
        for (const auto& f : st.fields) {
            fields.push_back({{"type", f.type}, {"name", f.name}, {"size", f.size}, {"offset", f.offset}});
        }
        structs.push_back({{"name", st.name}, {"size", st.size}, {"align", st.align},
                           {"line", st.line}, {"fields", fields}});
    }
    return json{{"version", 1}, {"label", s.label}, {"symbols", s.symbols}, {"structs", structs}};
}

} // namespace

const char* AbiGuard::severityLabel(AbiSeverity s) {
    switch (s) {
    case AbiSeverity::Info: return "info";
    case AbiSeverity::Warning: return "warning";
    case AbiSeverity::Breaking: return "breaking";
    }
    return "info";
}

void AbiGuard::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "ABI & Public API Compatibility Checker";
    m.version = "1.0.0";
    m.kind = ExtensionKind::Analyzer;
    m.capabilities = {"cpp.analyze", "workspace.read", "workspace.write", "diagnostics.publish",
                      "ui.canvas"};
    m.requiresExtensions = {{"zd.ui.struct_layout", "", true, true},
                            {"zd.debug.symbols", "", true, true}};
    m.provides = {"cpp.abi_guard", "cpp.abi_baseline"};
    m.ownsTargets = {"abi_guard_panel"};
    m.priority = 62;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));
    emitInfo(pulse, kPulseSource, "ABI_GUARD_READY", "ABI Compatibility Checker loaded",
             {"open_abi_guard", "inspect_extensions"});
}

std::vector<std::string> AbiGuard::parseExportedSymbols(const std::string& dumpText) {
    std::vector<std::string> out;
    static const std::regex kNm(R"(^\s*(?:[0-9A-Fa-f]+\s+)?[TtDdBbRrVvWwGgSs]\s+([^\s]+)\s*$)");
    static const std::regex kDumpbin(R"(^\s*[0-9]+\s+[0-9A-Fa-f]+\s+[0-9A-Fa-f]+\s+([^\s]+)(?:\s+=\s+([^\s]+))?)");
    static const std::regex kObjdump(R"(^\s*[0-9A-Fa-f]+\s+\S+\s+\S+\s+\S+\s+\S+\s+([A-Za-z_][A-Za-z0-9_@.]*))");

    for (const auto& rawLine : splitLines(dumpText)) {
        const std::string line = trimCopy(rawLine);
        if (line.empty()) continue;
        std::smatch m;
        std::string name;
        if (std::regex_match(line, m, kNm)) {
            name = m[1].str();
        } else if (std::regex_match(line, m, kDumpbin)) {
            name = m[1].str();
            if (m[2].matched && !m[2].str().empty()) name = m[2].str();
        } else if (std::regex_match(line, m, kObjdump)) {
            name = m[1].str();
        }
        if (name.empty()) continue;
        const std::string lname = toLowerCopy(name);
        if (lname == "ordinal" || lname == "hint" || lname == "rva" || lname == "name") continue;
        out.push_back(name);
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::vector<AbiStructInfo> AbiGuard::parsePublicStructs(const std::string& headersSource,
                                                        std::size_t packValue) {
    const auto reports = StructLayoutAnalyzer::analyzeCode(headersSource, packValue);
    const auto lines = splitLines(headersSource);
    std::vector<AbiStructInfo> out;
    for (const auto& rep : reports) {
        AbiStructInfo st;
        st.name = rep.structName;
        st.size = rep.totalSize;
        st.align = rep.maxAlign;
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const std::string& l = lines[i];
            const auto pStruct = l.find("struct " + rep.structName);
            const auto pClass = l.find("class " + rep.structName);
            if (pStruct != std::string::npos || pClass != std::string::npos) {
                st.line = static_cast<int>(i + 1);
                break;
            }
        }
        for (const auto& f : rep.fields) {
            AbiStructField af;
            af.type = f.type;
            af.name = f.name;
            af.size = f.sizeBytes * std::max<std::size_t>(1, f.arrayCount);
            af.offset = f.offsetBytes;
            st.fields.push_back(std::move(af));
        }
        out.push_back(std::move(st));
    }
    return out;
}

AbiSnapshot AbiGuard::capture(const std::vector<std::filesystem::path>& headers,
                              const std::string& symbolDumpText, const std::string& label) {
    AbiSnapshot snap;
    snap.label = label;
    std::string combined;
    for (const auto& h : headers) {
        std::string text;
        std::string err;
        if (!readTextFileLimited(h, 8u * 1024u * 1024u, text, &err)) {
            snap.error = err;
            return snap;
        }
        if (snap.label.empty()) snap.label = genericPath(h);
        combined += text;
        combined.push_back('\n');
    }
    snap.structs = parsePublicStructs(combined);
    snap.symbols = parseExportedSymbols(symbolDumpText);
    snap.ok = true;
    return snap;
}

std::string AbiGuard::toJson(const AbiSnapshot& snapshot) {
    return snapshotToJson(snapshot).dump(2) + "\n";
}

bool AbiGuard::fromJson(const std::string& jsonText, AbiSnapshot& out, std::string* errorOut) {
    json doc = json::parse(jsonText, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) {
        if (errorOut) *errorOut = "Invalid ABI baseline JSON.";
        return false;
    }
    AbiSnapshot snap;
    if (doc.contains("label") && doc["label"].is_string()) snap.label = doc["label"].get<std::string>();
    if (doc.contains("symbols") && doc["symbols"].is_array()) {
        for (const auto& s : doc["symbols"]) {
            if (s.is_string()) snap.symbols.push_back(s.get<std::string>());
        }
    }
    if (doc.contains("structs") && doc["structs"].is_array()) {
        for (const auto& st : doc["structs"]) {
            if (!st.is_object()) continue;
            AbiStructInfo info;
            if (st.contains("name") && st["name"].is_string()) info.name = st["name"].get<std::string>();
            if (st.contains("size") && st["size"].is_number_unsigned()) info.size = st["size"].get<std::size_t>();
            if (st.contains("align") && st["align"].is_number_unsigned()) info.align = st["align"].get<std::size_t>();
            if (st.contains("line") && st["line"].is_number_integer()) info.line = st["line"].get<int>();
            if (st.contains("fields") && st["fields"].is_array()) {
                for (const auto& f : st["fields"]) {
                    if (!f.is_object()) continue;
                    AbiStructField fld;
                    if (f.contains("type") && f["type"].is_string()) fld.type = f["type"].get<std::string>();
                    if (f.contains("name") && f["name"].is_string()) fld.name = f["name"].get<std::string>();
                    if (f.contains("size") && f["size"].is_number_unsigned()) fld.size = f["size"].get<std::size_t>();
                    if (f.contains("offset") && f["offset"].is_number_unsigned()) fld.offset = f["offset"].get<std::size_t>();
                    info.fields.push_back(std::move(fld));
                }
            }
            snap.structs.push_back(std::move(info));
        }
    }
    snap.ok = true;
    out = std::move(snap);
    return true;
}

AbiComparison AbiGuard::compare(const AbiSnapshot& baseline, const AbiSnapshot& current) {
    AbiComparison cmp;
    if (!baseline.ok || !current.ok) {
        cmp.error = !baseline.ok ? "Baseline snapshot is invalid." : "Current snapshot is invalid.";
        return cmp;
    }
    const std::string file = !current.label.empty() ? current.label : baseline.label;

    std::set<std::string> baseSyms(baseline.symbols.begin(), baseline.symbols.end());
    std::set<std::string> curSyms(current.symbols.begin(), current.symbols.end());
    for (const auto& s : baseSyms) {
        if (!curSyms.count(s)) {
            addFinding(cmp, AbiSeverity::Breaking, "symbol_removed", s,
                       "Exported symbol was removed from the current build.", file, 1);
        }
    }
    for (const auto& s : curSyms) {
        if (!baseSyms.count(s)) {
            addFinding(cmp, AbiSeverity::Info, "symbol_added", s,
                       "New exported symbol added.", file, 1);
        }
    }

    std::map<std::string, const AbiStructInfo*> baseStructs;
    std::map<std::string, const AbiStructInfo*> curStructs;
    for (const auto& st : baseline.structs) baseStructs[st.name] = &st;
    for (const auto& st : current.structs) curStructs[st.name] = &st;

    for (const auto& [name, bst] : baseStructs) {
        const auto it = curStructs.find(name);
        if (it == curStructs.end()) {
            addFinding(cmp, AbiSeverity::Breaking, "struct_removed", name,
                       "Public struct/class was removed.", file, bst->line);
            continue;
        }
        const AbiStructInfo& cst = *it->second;
        if (bst->size != cst.size) {
            addFinding(cmp, AbiSeverity::Breaking, "struct_size_changed", name,
                       "sizeof changed from " + std::to_string(bst->size) + " to " +
                           std::to_string(cst.size) + " bytes.",
                       file, cst.line);
        }
        if (bst->align != cst.align) {
            addFinding(cmp, AbiSeverity::Breaking, "struct_align_changed", name,
                       "Alignment changed from " + std::to_string(bst->align) + " to " +
                           std::to_string(cst.align) + " bytes.",
                       file, cst.line);
        }
        std::map<std::string, const AbiStructField*> bFields;
        std::map<std::string, const AbiStructField*> cFields;
        for (const auto& f : bst->fields) bFields[f.name] = &f;
        for (const auto& f : cst.fields) cFields[f.name] = &f;
        for (const auto& [fname, bf] : bFields) {
            const auto cfIt = cFields.find(fname);
            if (cfIt == cFields.end()) {
                addFinding(cmp, AbiSeverity::Breaking, "field_removed", name + "::" + fname,
                           "Field was removed (was " + structTypeKey(*bf) + " at offset " +
                               std::to_string(bf->offset) + ").",
                           file, cst.line);
                continue;
            }
            const AbiStructField& cf = *cfIt->second;
            if (bf->offset != cf.offset) {
                addFinding(cmp, AbiSeverity::Breaking, "field_offset_changed", name + "::" + fname,
                           "Offset changed from " + std::to_string(bf->offset) + " to " +
                               std::to_string(cf.offset) + " bytes.",
                           file, cst.line);
            }
            if (bf->size != cf.size || bf->type != cf.type) {
                addFinding(cmp, AbiSeverity::Breaking, "field_type_changed", name + "::" + fname,
                           "Type/size changed from " + structTypeKey(*bf) + " (" +
                               std::to_string(bf->size) + "B) to " + structTypeKey(cf) + " (" +
                               std::to_string(cf.size) + "B).",
                           file, cst.line);
            }
        }
        for (const auto& [fname, cf] : cFields) {
            if (!bFields.count(fname)) {
                addFinding(cmp, AbiSeverity::Warning, "field_added", name + "::" + fname,
                           "Field added (" + structTypeKey(*cf) + " at offset " +
                               std::to_string(cf->offset) + ").",
                           file, cst.line);
            }
        }
    }
    for (const auto& [name, cst] : curStructs) {
        if (!baseStructs.count(name)) {
            addFinding(cmp, AbiSeverity::Info, "struct_added", name,
                       "New public struct/class added (" + std::to_string(cst->size) + " bytes).",
                       file, cst->line);
        }
    }
    cmp.ok = true;
    return cmp;
}

std::string AbiGuard::toMarkdown(const AbiComparison& comparison,
                                 const std::string& baselineLabel,
                                 const std::string& currentLabel) {
    std::string md = "# ABI & Public API Compatibility Report\n\n";
    md += "- Baseline: `" + baselineLabel + "`\n";
    md += "- Current: `" + currentLabel + "`\n";
    md += "- Breaking: " + std::to_string(comparison.breaking) + "  |  Warnings: " +
          std::to_string(comparison.warnings) + "  |  Info: " + std::to_string(comparison.info) + "\n\n";
    if (!comparison.ok) {
        md += "**Comparison failed:** " + comparison.error + "\n";
        return md;
    }
    if (comparison.findings.empty()) {
        md += "No ABI or public API differences detected.\n";
        return md;
    }
    md += "| Severity | Category | Subject | Detail |\n|---|---|---|---|\n";
    for (const auto& f : comparison.findings) {
        md += "| " + std::string(severityLabel(f.severity)) + " | " + f.category + " | `" +
              f.subject + "` | " + f.detail + " |\n";
    }
    return md;
}

AbiComparison AbiGuard::compareAndNotify(const AbiSnapshot& baseline,
                                         const AbiSnapshot& current,
                                         zd::events::EventHub* pulse) const {
    AbiComparison cmp = compare(baseline, current);
    if (!cmp.ok) {
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "ABI_COMPARE_FAILED", "ABI comparison failed", cmp.error,
                  current.label.empty() ? baseline.label : current.label, 1,
                  {"open_abi_guard"}, "ext.abi_guard.compare.failed");
        return cmp;
    }
    if (cmp.breaking > 0) {
        const AbiFinding* top = nullptr;
        std::string preview;
        int shown = 0;
        for (const auto& f : cmp.findings) {
            if (f.severity != AbiSeverity::Breaking) continue;
            if (!top) top = &f;
            if (shown < 4) {
                if (!preview.empty()) preview += "; ";
                preview += f.subject + ": " + f.detail;
                ++shown;
            }
        }
        const int extra = cmp.breaking > shown ? cmp.breaking - shown : 0;
        if (extra > 0) preview += "; +" + std::to_string(extra) + " more";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "ABI_BREAKING_CHANGES",
                  "ABI break: " + std::to_string(cmp.breaking) + " breaking change(s)",
                  preview, top ? top->resourceFile : std::string{},
                  top ? top->resourceLine : 1, {"open_abi_guard", "inspect_extensions"},
                  "ext.abi_guard.breaking");
    } else if (cmp.warnings > 0) {
        if (pulse) pulse->resolveByCodePrefix("ABI_BREAKING_CHANGES");
        const AbiFinding* top = nullptr;
        for (const auto& f : cmp.findings) {
            if (f.severity == AbiSeverity::Warning) { top = &f; break; }
        }
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "ABI_API_WARNINGS",
                  "ABI/API changes: " + std::to_string(cmp.warnings) + " warning(s)",
                  top ? top->subject + ": " + top->detail : std::string{},
                  top ? top->resourceFile : std::string{}, top ? top->resourceLine : 1,
                  {"open_abi_guard"}, "ext.abi_guard.warnings");
    } else {
        if (pulse) {
            pulse->resolveByCodePrefix("ABI_BREAKING_CHANGES");
            pulse->resolveByCodePrefix("ABI_API_WARNINGS");
        }
        emitInfo(pulse, kPulseSource, "ABI_COMPATIBLE",
                 "ABI compatible: no breaking API changes", {"open_abi_guard"});
    }
    return cmp;
}

bool AbiGuard::saveBaseline(const std::filesystem::path& path, const AbiSnapshot& snapshot,
                            zd::preservation::PreservationService& preservation,
                            zd::resolver::OperationCoordinator& coordinator,
                            zd::events::EventHub* pulse, std::string* errorOut) {
    const auto lease = coordinator.tryAcquire("ext:abi_guard:baseline", kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite,
                                              std::chrono::seconds(30));
    if (!lease.valid()) {
        if (errorOut) *errorOut = "ABI baseline file is locked by another operation.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "ABI_BASELINE_BUSY", "ABI baseline save blocked by lease",
                  "Another operation holds an exclusive write lease.", genericPath(path), 1,
                  {"open_abi_guard"}, "ext.abi_guard.baseline.busy");
        return false;
    }
    batch7::LeaseGuard guard(coordinator, lease);
    if (!snapshot.ok) {
        if (errorOut) *errorOut = "Cannot save an invalid ABI snapshot.";
        return false;
    }
    const auto saved = preservation.atomicSave(path, toJson(snapshot), "abi_baseline");
    guard.releaseNow();
    if (!saved.ok) {
        if (errorOut) *errorOut = saved.error;
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "ABI_BASELINE_SAVE_FAILED", "ABI baseline save failed", saved.error,
                  genericPath(path), 1, {"open_abi_guard"});
        return false;
    }
    emitInfo(pulse, kPulseSource, "ABI_BASELINE_SAVED",
             "ABI baseline saved (" + std::to_string(snapshot.symbols.size()) + " symbols, " +
                 std::to_string(snapshot.structs.size()) + " structs)",
             {"open_abi_guard"});
    return true;
}

bool AbiGuard::loadBaseline(const std::filesystem::path& path, AbiSnapshot& out,
                            zd::resolver::OperationCoordinator& coordinator,
                            zd::events::EventHub* pulse, std::string* errorOut) {
    const auto lease = coordinator.tryAcquire("ext:abi_guard:read", kExtensionId,
                                              zd::resolver::LeaseMode::SharedRead,
                                              std::chrono::seconds(30));
    if (!lease.valid()) {
        if (errorOut) *errorOut = "ABI baseline file is locked by an exclusive operation.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "ABI_BASELINE_BUSY", "ABI baseline load blocked by lease",
                  "Another operation holds an exclusive write lease.", genericPath(path), 1,
                  {"open_abi_guard"});
        return false;
    }
    batch7::LeaseGuard guard(coordinator, lease);
    std::string text;
    std::string err;
    const bool readOk = readTextFileLimited(path, 16u * 1024u * 1024u, text, &err);
    guard.releaseNow();
    if (!readOk) {
        if (errorOut) *errorOut = err;
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "ABI_BASELINE_READ_FAILED", "Could not read ABI baseline", err,
                  genericPath(path), 1, {"open_abi_guard"});
        return false;
    }
    std::string parseErr;
    AbiSnapshot snap;
    if (!fromJson(text, snap, &parseErr)) {
        if (errorOut) *errorOut = parseErr;
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "ABI_BASELINE_INVALID", "Invalid ABI baseline", parseErr,
                  genericPath(path), 1, {"open_abi_guard"});
        return false;
    }
    out = std::move(snap);
    return true;
}

bool AbiGuard::exportReport(const std::filesystem::path& path, const AbiComparison& comparison,
                            const std::string& baselineLabel, const std::string& currentLabel,
                            zd::preservation::PreservationService& preservation,
                            zd::resolver::OperationCoordinator& coordinator,
                            zd::events::EventHub* pulse, std::string* errorOut) {
    const auto lease = coordinator.tryAcquire("ext:abi_guard:report", kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite,
                                              std::chrono::seconds(30));
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Could not acquire exclusive export lease.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "ABI_REPORT_BUSY", "ABI report export blocked by lease",
                  "Another operation holds an exclusive write lease.", genericPath(path), 1,
                  {"open_abi_guard"});
        return false;
    }
    batch7::LeaseGuard guard(coordinator, lease);
    const auto saved = preservation.atomicSave(path, toMarkdown(comparison, baselineLabel, currentLabel),
                                               "abi_report");
    guard.releaseNow();
    if (!saved.ok) {
        if (errorOut) *errorOut = saved.error;
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "ABI_REPORT_FAILED", "ABI report export failed", saved.error,
                  genericPath(path), 1, {"open_abi_guard"});
        return false;
    }
    emitInfo(pulse, kPulseSource, "ABI_REPORT_EXPORTED", "ABI compatibility report exported",
             {"open_abi_guard"});
    return true;
}

} // namespace zd::extensions
