// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/fuzz_lab.hpp"

#include "extensions/batch7_common.hpp"
#include "util/win_proc.hpp"

#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>

namespace zd::extensions {

namespace {

using namespace batch7;

std::string sanitizeIdent(const std::string& name) {
    std::string out;
    for (char c : name) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') out.push_back(c);
        else if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') out.push_back(c);
        else out.push_back('_');
    }
    if (out.empty() || std::isdigit(static_cast<unsigned char>(out[0]))) out.insert(out.begin(), '_');
    return out;
}

bool hasCppExt(const std::string& extLower) {
    return extLower == ".cpp" || extLower == ".cc" || extLower == ".cxx" || extLower == ".c";
}

std::string detectSignal(const std::string& raw) {
    const std::string low = toLowerCopy(raw);
    if (low.find("addresssanitizer") != std::string::npos) return "ASan";
    if (low.find("threadsanitizer") != std::string::npos) return "TSan";
    if (low.find("undefinedbehaviorsanitizer") != std::string::npos ||
        low.find("runtime error:") != std::string::npos) {
        return "UBSan";
    }
    if (low.find("sigfpe") != std::string::npos || low.find("division by zero") != std::string::npos) {
        return "FPE";
    }
    if (low.find("sigsegv") != std::string::npos || low.find("segmentation fault") != std::string::npos ||
        low.find("deadlysignal") != std::string::npos) {
        return "SEGV";
    }
    if (low.find("sigabrt") != std::string::npos || low.find("abort") != std::string::npos) return "abort";
    if (low.find("timeout") != std::string::npos || low.find("oom") != std::string::npos) return "limit";
    return "crash";
}

std::string replaceHexTokens(const std::string& line) {
    std::string out;
    for (std::size_t i = 0; i < line.size();) {
        if (line[i] == '0' && i + 1 < line.size() && (line[i + 1] == 'x' || line[i + 1] == 'X')) {
            std::size_t j = i + 2;
            while (j < line.size() && std::isxdigit(static_cast<unsigned char>(line[j]))) ++j;
            if (j > i + 2) {
                out += "0x?";
                i = j;
                continue;
            }
        }
        out.push_back(line[i]);
        ++i;
    }
    return out;
}

std::string fileExtensionLower(const std::filesystem::path& p) {
    return toLowerCopy(p.extension().string());
}

} // namespace

void FuzzLab::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "LibFuzzer/AFL Harness & Corpus Manager";
    m.version = "1.0.0";
    m.kind = ExtensionKind::ToolIntegration;
    m.capabilities = {"workspace.read", "workspace.write", "process.spawn", "diagnostics.publish",
                      "ui.canvas"};
    m.requiresExtensions = {{"zd.test.adapters", "", true, true}};
    m.provides = {"cpp.fuzz_lab", "cpp.fuzz_harness"};
    m.ownsTargets = {"fuzz_lab_panel"};
    m.priority = 58;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));
    emitInfo(pulse, kPulseSource, "FUZZ_LAB_READY", "Fuzz Lab loaded",
             {"open_fuzz_lab", "inspect_extensions"});
}

std::string FuzzLab::generateHarness(const std::string& targetName,
                                     const std::string& functionSignature,
                                     const std::string& engine) {
    const std::string ident = sanitizeIdent(targetName.empty() ? "target" : targetName);
    const std::string sig = functionSignature.empty()
                                ? "static int fuzzOneInput(const uint8_t* data, size_t size)"
                                : functionSignature;
    std::ostringstream ss;
    ss << "// Fuzz harness scaffold for target: " << (targetName.empty() ? ident : targetName) << "\n";
    ss << "// Engine: " << (engine.empty() ? "libfuzzer" : engine) << "\n";
    ss << "// Replace the placeholder inside fuzzOneInput with a call into your parser.\n";
    ss << "#include <cstddef>\n";
    ss << "#include <cstdint>\n";
    ss << "#include <cstdio>\n";
    ss << "#include <vector>\n\n";
    ss << "// Entry point signature: " << sig << "\n";
    ss << "static int fuzzOneInput_" << ident << "(const uint8_t* data, size_t size) {\n";
    ss << "    if (data == nullptr || size == 0) return 0;\n";
    ss << "    // Placeholder sink so the harness is always optimisable and side-effect free.\n";
    ss << "    volatile uint8_t sink = data[size - 1];\n";
    ss << "    (void)sink;\n";
    ss << "    return 0;\n";
    ss << "}\n\n";
    const std::string eng = toLowerCopy(engine.empty() ? "libfuzzer" : engine);
    if (eng == "libfuzzer") {
        ss << "extern \"C\" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {\n";
        ss << "    return fuzzOneInput_" << ident << "(data, size);\n";
        ss << "}\n";
    } else {
        ss << "int main(int argc, char** argv) {\n";
        ss << "    if (argc < 2) {\n";
        ss << "        std::vector<uint8_t> buf;\n";
        ss << "        uint8_t chunk[4096];\n";
        ss << "        std::size_t n = 0;\n";
        ss << "        while ((n = std::fread(chunk, 1, sizeof(chunk), stdin)) > 0) {\n";
        ss << "            buf.insert(buf.end(), chunk, chunk + n);\n";
        ss << "        }\n";
        ss << "        return buf.empty() ? 0 : fuzzOneInput_" << ident << "(buf.data(), buf.size());\n";
        ss << "    }\n";
        ss << "    std::FILE* f = std::fopen(argv[1], \"rb\");\n";
        ss << "    if (!f) return 0;\n";
        ss << "    std::vector<uint8_t> buf;\n";
        ss << "    uint8_t chunk[4096];\n";
        ss << "    std::size_t n = 0;\n";
        ss << "    while ((n = std::fread(chunk, 1, sizeof(chunk), f)) > 0) {\n";
        ss << "        buf.insert(buf.end(), chunk, chunk + n);\n";
        ss << "    }\n";
        ss << "    std::fclose(f);\n";
        ss << "    return buf.empty() ? 0 : fuzzOneInput_" << ident << "(buf.data(), buf.size());\n";
        ss << "}\n";
    }
    return ss.str();
}

std::vector<FuzzTarget> FuzzLab::discoverTargets(const std::filesystem::path& root) {
    std::vector<FuzzTarget> out;
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec)) return out;
    int scanned = 0;
    for (std::filesystem::recursive_directory_iterator it(
             root, std::filesystem::directory_options::skip_permission_denied, ec),
         end;
         it != end && !ec && scanned < 4000; it.increment(ec)) {
        ++scanned;
        if (!it->is_regular_file(ec)) continue;
        const auto& p = it->path();
        const std::string ext = fileExtensionLower(p);
        if (!hasCppExt(ext)) continue;
        const std::string stem = p.stem().string();
        std::string content;
        if (!readTextFileLimited(p, 512u * 1024u, content, nullptr)) continue;
        const std::string lowStem = toLowerCopy(stem);
        const bool nameHit = lowStem.find("fuzz") != std::string::npos;
        const bool contentHit = content.find("LLVMFuzzerTestOneInput") != std::string::npos ||
                                content.find("__AFL") != std::string::npos;
        if (!nameHit && !contentHit) continue;
        FuzzTarget t;
        t.name = stem;
        t.path = genericPath(p);
        if (content.find("LLVMFuzzerTestOneInput") != std::string::npos) t.engine = "libfuzzer";
        else if (content.find("__AFL") != std::string::npos || lowStem.find("afl") != std::string::npos) t.engine = "afl";
        else t.engine = "standalone";
        std::error_code cec;
        const auto corpusNamed = root / "corpus" / stem;
        const auto corpusRoot = root / "corpus";
        if (std::filesystem::is_directory(corpusNamed, cec)) t.corpusDir = genericPath(corpusNamed);
        else if (std::filesystem::is_directory(corpusRoot, cec)) t.corpusDir = genericPath(corpusRoot);
        else t.corpusDir = genericPath(corpusRoot);
        out.push_back(std::move(t));
    }
    std::sort(out.begin(), out.end(),
              [](const FuzzTarget& a, const FuzzTarget& b) { return a.name < b.name; });
    return out;
}

CorpusStats FuzzLab::inspectCorpus(const std::filesystem::path& dir) {
    CorpusStats stats;
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) return stats;
    int count = 0;
    for (std::filesystem::directory_iterator it(dir, ec), end; it != end && !ec && count < 4000;
         it.increment(ec)) {
        ++count;
        if (!it->is_regular_file(ec)) continue;
        const auto sz = it->file_size(ec);
        if (ec) continue;
        stats.entries.emplace_back(it->path().filename().string(), static_cast<std::size_t>(sz));
        stats.totalBytes += static_cast<int>(sz);
    }
    stats.files = static_cast<int>(stats.entries.size());
    std::sort(stats.entries.begin(), stats.entries.end(),
              [](const auto& a, const auto& b) {
                  if (a.second != b.second) return a.second > b.second;
                  return a.first < b.first;
              });
    return stats;
}

std::string FuzzLab::normalizeCrashText(const std::string& raw) {
    const auto lines = splitLines(raw);
    std::vector<std::string> kept;
    for (const auto& line : lines) {
        const std::string t = trimCopy(line);
        if (t.empty()) continue;
        if (t.rfind("==", 0) == 0 || t.rfind("INFO:", 0) == 0 || t.rfind("NOTE:", 0) == 0 ||
            t.rfind("MS:", 0) == 0 || t.rfind("stat::", 0) == 0) {
            continue;
        }
        if (t.rfind("SUMMARY:", 0) == 0) continue;
        kept.push_back(replaceHexTokens(t));
        if (kept.size() >= 24) break;
    }
    if (kept.empty()) {
        std::string fallback = trimCopy(raw);
        if (fallback.size() > 240) fallback.resize(240);
        return fallback;
    }
    std::string joined;
    for (const auto& l : kept) {
        joined += l;
        joined += "\n";
    }
    return joined;
}

std::vector<FuzzCrash> FuzzLab::dedupeCrashTexts(
    const std::vector<std::pair<std::string, std::string>>& artifacts) {
    std::vector<FuzzCrash> out;
    std::set<std::string> seen;
    for (const auto& [label, raw] : artifacts) {
        const std::string normalized = normalizeCrashText(raw);
        const std::string hash = hex64(fnv1a64(normalized.empty() ? label : normalized));
        if (!seen.insert(hash).second) continue;
        FuzzCrash crash;
        crash.hash = hash;
        crash.dedupKey = std::string(kPulseSource) + ".crash." + hash;
        crash.artifactPath = label;
        crash.signal = detectSignal(raw);
        std::string summary;
        for (const auto& line : splitLines(raw)) {
            const std::string t = trimCopy(line);
            if (t.empty() || t.rfind("==", 0) == 0) continue;
            summary = t;
            break;
        }
        if (summary.empty()) summary = label;
        if (summary.size() > 180) summary.resize(180);
        crash.stackSummary = summary;
        out.push_back(std::move(crash));
        if (out.size() >= 64) break;
    }
    return out;
}

std::vector<FuzzCrash> FuzzLab::collectCrashArtifacts(const std::filesystem::path& artifactDir) {
    std::vector<std::pair<std::string, std::string>> found;
    std::error_code ec;
    if (!std::filesystem::is_directory(artifactDir, ec)) return {};
    int count = 0;
    for (std::filesystem::directory_iterator it(artifactDir, ec), end;
         it != end && !ec && count < 1024; it.increment(ec)) {
        ++count;
        if (!it->is_regular_file(ec)) continue;
        const std::string name = it->path().filename().string();
        if (name.rfind("README", 0) == 0) continue;
        std::string text;
        if (!readTextFileLimited(it->path(), 256u * 1024u, text, nullptr)) continue;
        found.emplace_back(genericPath(it->path()), std::move(text));
    }
    std::sort(found.begin(), found.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    return dedupeCrashTexts(found);
}

std::string FuzzLab::buildRunArgsPreview(const FuzzRunConfig& config) {
    std::ostringstream ss;
    const std::string engine = toLowerCopy(config.engine.empty() ? "libfuzzer" : config.engine);
    if (engine == "libfuzzer") {
        ss << (config.targetExe.empty() ? "fuzz_target" : config.targetExe) << " [corpus] -max_total_time="
           << config.maxTotalTimeSec << " -artifact_prefix=[artifacts]/";
    } else if (engine == "afl") {
        ss << (config.targetExe.empty() ? "afl-fuzz" : config.targetExe) << " -i [corpus] -o [artifacts] -V "
           << config.maxTotalTimeSec << " -- " << (config.targetBinary.empty() ? "[target]" : config.targetBinary);
    } else {
        ss << (config.targetExe.empty() ? "fuzz_target" : config.targetExe) << " [args]";
    }
    for (const auto& a : config.extraArgs) ss << " " << a;
    return ss.str();
}

bool FuzzLab::scaffoldTarget(const std::filesystem::path& root,
                             const std::string& name,
                             const std::string& functionSignature,
                             const std::string& engine,
                             zd::preservation::PreservationService& preservation,
                             zd::resolver::OperationCoordinator& coordinator,
                             zd::events::EventHub* pulse,
                             std::string* errorOut) const {
    const std::string cleanName = trimCopy(name);
    if (cleanName.empty()) {
        if (errorOut) *errorOut = "Target name must not be empty.";
        return false;
    }
    for (char c : cleanName) {
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-')) {
            if (errorOut) *errorOut = "Target name may only contain letters, digits, '_' or '-'.";
            return false;
        }
    }
    const std::string eng = toLowerCopy(engine.empty() ? "libfuzzer" : engine);
    if (eng != "libfuzzer" && eng != "afl" && eng != "standalone") {
        if (errorOut) *errorOut = "Unsupported fuzz engine: " + eng;
        return false;
    }
    const auto lease = coordinator.tryAcquire("ext:fuzz_lab:scaffold", kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite,
                                              std::chrono::seconds(30));
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Fuzz scaffold store is locked by another exclusive operation.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "FUZZ_SCAFFOLD_BUSY",
                  "Fuzz scaffold busy", *errorOut, {}, 0, {"open_fuzz_lab"},
                  "ext.fuzz_lab.scaffold.busy");
        return false;
    }
    batch7::LeaseGuard guard(coordinator, lease);
    const std::string stem = (cleanName.size() > 5 && cleanName.compare(cleanName.size() - 5, 5, "_fuzz") == 0)
                                 ? cleanName
                                 : cleanName + "_fuzz";
    const auto fuzzDir = root / "fuzz";
    const auto filePath = fuzzDir / (stem + ".cpp");
    const auto corpusDir = root / "corpus" / cleanName;
    std::error_code ec;
    std::filesystem::create_directories(fuzzDir, ec);
    std::filesystem::create_directories(corpusDir, ec);
    const std::string harness = generateHarness(cleanName, functionSignature, eng);
    const auto saved = preservation.atomicSave(filePath, harness, "fuzz_scaffold");
    guard.releaseNow();
    if (!saved.ok) {
        if (errorOut) *errorOut = saved.error;
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Error, "FUZZ_SCAFFOLD_FAILED",
                  "Failed to scaffold fuzz harness", saved.error, genericPath(filePath), 1,
                  {"open_fuzz_lab"}, "ext.fuzz_lab.scaffold.failed");
        return false;
    }
    emitInfo(pulse, kPulseSource, "FUZZ_SCAFFOLD_SAVED",
             "Fuzz harness scaffolded: " + genericPath(filePath), {"open_fuzz_lab"});
    return true;
}

bool FuzzLab::importCorpus(const std::filesystem::path& sourceDir,
                           const std::filesystem::path& corpusDir,
                           zd::preservation::PreservationService& preservation,
                           zd::resolver::OperationCoordinator& coordinator,
                           zd::events::EventHub* pulse,
                           int* importedOut,
                           std::string* errorOut) const {
    if (importedOut) *importedOut = 0;
    std::error_code ec;
    if (!std::filesystem::is_directory(sourceDir, ec)) {
        if (errorOut) *errorOut = "Seed source directory does not exist: " + genericPath(sourceDir);
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "FUZZ_CORPUS_IMPORT_FAILED",
                  "Corpus import failed", *errorOut, genericPath(sourceDir), 0, {"open_fuzz_lab"},
                  "ext.fuzz_lab.corpus.import.failed");
        return false;
    }
    const auto lease = coordinator.tryAcquire("ext:fuzz_lab:corpus", kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite,
                                              std::chrono::seconds(60));
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Corpus store is locked by another exclusive operation.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "FUZZ_CORPUS_BUSY",
                  "Corpus import busy", *errorOut, {}, 0, {"open_fuzz_lab"}, "ext.fuzz_lab.corpus.busy");
        return false;
    }
    batch7::LeaseGuard guard(coordinator, lease);
    std::filesystem::create_directories(corpusDir, ec);
    int imported = 0;
    int scanned = 0;
    std::string firstError;
    for (std::filesystem::directory_iterator it(sourceDir, ec), end;
         it != end && !ec && scanned < 500; it.increment(ec)) {
        ++scanned;
        if (!it->is_regular_file(ec)) continue;
        const auto sz = it->file_size(ec);
        if (ec || sz > 4u * 1024u * 1024u) continue;
        std::ifstream in(it->path(), std::ios::binary);
        if (!in) continue;
        std::ostringstream ss;
        ss << in.rdbuf();
        const std::string bytes = ss.str();
        const std::string base = it->path().stem().string();
        const std::string ext = it->path().extension().string();
        auto target = corpusDir / (base + ext);
        if (std::filesystem::exists(target, ec)) {
            const std::string h = hex64(fnv1a64(bytes)).substr(0, 8);
            target = corpusDir / (base + "_" + h + ext);
        }
        const auto saved = preservation.atomicSave(target, bytes, "fuzz_corpus_import");
        if (!saved.ok) {
            if (firstError.empty()) firstError = saved.error;
            continue;
        }
        ++imported;
    }
    guard.releaseNow();
    if (importedOut) *importedOut = imported;
    if (imported == 0 && !firstError.empty()) {
        if (errorOut) *errorOut = firstError;
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "FUZZ_CORPUS_IMPORT_FAILED",
                  "Corpus import failed", firstError, genericPath(corpusDir), 0, {"open_fuzz_lab"},
                  "ext.fuzz_lab.corpus.import.failed");
        return false;
    }
    emitInfo(pulse, kPulseSource, "FUZZ_CORPUS_IMPORTED",
             "Imported " + std::to_string(imported) + " corpus file(s)", {"open_fuzz_lab"});
    return true;
}

FuzzRunResult FuzzLab::runTarget(const FuzzRunConfig& config,
                                 const std::filesystem::path& cwd,
                                 unsigned long timeoutMs,
                                 zd::resolver::OperationCoordinator& coordinator,
                                 zd::events::EventHub* pulse) const {
    FuzzRunResult res;
    res.engine = toLowerCopy(config.engine.empty() ? "libfuzzer" : config.engine);
    if (res.engine != "libfuzzer" && res.engine != "afl" && res.engine != "standalone") {
        res.error = "Unsupported fuzz engine: " + res.engine;
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "FUZZ_ENGINE_UNKNOWN",
                  "Unknown fuzz engine", res.error, {}, 0, {"open_fuzz_lab"});
        return res;
    }
    std::string driverName = config.targetExe;
    if (res.engine == "afl" && driverName.empty()) driverName = "afl-fuzz";
    if (driverName.empty()) driverName = "fuzz_target";
    const auto driver = findTool(driverName);
    if (!driver) {
        res.error = "Fuzz executable not found: " + driverName;
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "FUZZ_TARGET_MISSING",
                  "Fuzz target not found", res.error, {}, 0, {"open_fuzz_lab", "inspect_toolchain"},
                  "ext.fuzz_lab.target.missing");
        return res;
    }
    if (res.engine == "afl" && config.targetBinary.empty()) {
        res.error = "AFL engine requires an instrumented target binary.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "FUZZ_TARGET_MISSING",
                  "AFL target binary not configured", res.error, {}, 0, {"open_fuzz_lab"});
        return res;
    }
    const auto lease = coordinator.tryAcquire("ext:fuzz_lab:run", kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite,
                                              std::chrono::seconds(600));
    if (!lease.valid()) {
        res.error = "Fuzz run cannot start: another fuzz or corpus operation holds the lease.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "FUZZ_RUN_BUSY",
                  "Fuzz Lab is busy", res.error, {}, 0, {"open_fuzz_lab"}, "ext.fuzz_lab.run.busy");
        return res;
    }
    batch7::LeaseGuard guard(coordinator, lease);
    const auto corpusDir = config.corpusDir.empty() ? (cwd / "corpus")
                                                    : resolvePath(cwd, config.corpusDir);
    const auto artifactDir = config.artifactDir.empty() ? (cwd / "fuzz_artifacts")
                                                        : resolvePath(cwd, config.artifactDir);
    std::error_code ec;
    std::filesystem::create_directories(corpusDir, ec);
    std::filesystem::create_directories(artifactDir, ec);

    std::vector<std::string> args;
    if (res.engine == "libfuzzer") {
        args.push_back(corpusDir.string());
        args.push_back("-max_total_time=" + std::to_string(std::max(1, config.maxTotalTimeSec)));
        args.push_back("-artifact_prefix=" + artifactDir.string() +
                       (artifactDir.string().empty() || artifactDir.string().back() == '/' ||
                                artifactDir.string().back() == '\\'
                            ? ""
                            : std::string(1, std::filesystem::path::preferred_separator)));
    } else if (res.engine == "afl") {
        args.push_back("-i");
        args.push_back(corpusDir.string());
        args.push_back("-o");
        args.push_back(artifactDir.string());
        args.push_back("-V");
        args.push_back(std::to_string(std::max(1, config.maxTotalTimeSec)));
        args.push_back("--");
        args.push_back(config.targetBinary);
    }
    for (const auto& a : config.extraArgs) args.push_back(a);

    const auto proc = zd::util::runProcessCapture(driver->string(), args, cwd, timeoutMs,
                                                  10u * 1024u * 1024u);
    res.started = proc.started;
    res.timedOut = proc.timedOut;
    res.exitCode = proc.exitCode;
    res.output = proc.stdoutText;
    if (!proc.stderrText.empty()) {
        if (!res.output.empty()) res.output += "\n";
        res.output += proc.stderrText;
    }
    if (res.output.size() > 512u * 1024u) res.output.resize(512u * 1024u);

    std::vector<std::pair<std::string, std::string>> inlineCrashes;
    const auto lines = splitLines(res.output);
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const std::string& l = lines[i];
        const bool hit = l.find("ERROR: AddressSanitizer") != std::string::npos ||
                         l.find("ERROR: UndefinedBehaviorSanitizer") != std::string::npos ||
                         l.find("runtime error:") != std::string::npos ||
                         l.find("==ERROR: ") != std::string::npos ||
                         l.find("ERROR: libFuzzer") != std::string::npos;
        if (!hit) continue;
        std::string context;
        for (std::size_t j = i; j < lines.size() && j < i + 16; ++j) {
            context += lines[j];
            context += "\n";
        }
        inlineCrashes.emplace_back("run_output", context);
        i = std::min(i + 15, lines.size());
    }
    auto artifacts = collectCrashArtifacts(artifactDir);
    for (const auto& c : dedupeCrashTexts(inlineCrashes)) {
        bool dup = false;
        for (const auto& existing : artifacts) {
            if (existing.hash == c.hash) { dup = true; break; }
        }
        if (!dup && artifacts.size() < 64) artifacts.push_back(c);
    }
    res.crashes = std::move(artifacts);
    guard.releaseNow();

    if (!proc.started) {
        res.error = proc.stderrText.empty() ? "Failed to spawn fuzz target." : proc.stderrText;
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "FUZZ_RUN_FAILED",
                  "Fuzz target failed to start", res.error, {}, 0, {"open_fuzz_lab"},
                  "ext.fuzz_lab.run.failed");
        return res;
    }
    if (!res.crashes.empty()) {
        for (std::size_t i = 0; i < res.crashes.size() && i < 8; ++i) {
            const auto& c = res.crashes[i];
            emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Error, "FUZZ_CRASH_FOUND",
                      "Fuzz crash [" + c.signal + "] " + c.hash.substr(0, 8), c.stackSummary,
                      c.artifactPath, 1, {"open_fuzz_lab", "open_fault_timeline"}, c.dedupKey);
        }
    } else if (pulse) {
        pulse->resolveByCodePrefix("FUZZ_CRASH_FOUND");
    }
    if (proc.timedOut) {
        res.error = "Fuzz run timed out after " + std::to_string(timeoutMs) + " ms.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "FUZZ_RUN_TIMEOUT",
                  "Fuzz run timed out", res.error, genericPath(corpusDir), 0, {"open_fuzz_lab"},
                  "ext.fuzz_lab.run.timeout");
        return res;
    }
    if (proc.exitCode != 0) {
        res.error = "Fuzz target exited with code " + std::to_string(proc.exitCode) + ".";
        if (res.crashes.empty()) {
            emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "FUZZ_RUN_EXIT",
                      "Fuzz target exited abnormally", res.error, {}, 0, {"open_fuzz_lab"},
                      "ext.fuzz_lab.run.exit");
        }
        return res;
    }
    res.ok = true;
    emitInfo(pulse, kPulseSource, "FUZZ_RUN_OK",
             "Fuzz run completed (" + std::to_string(res.crashes.size()) + " crash artifact(s))",
             {"open_fuzz_lab"});
    return res;
}

void FuzzLab::cancelActiveRun(zd::resolver::OperationCoordinator& coordinator,
                              zd::events::EventHub* pulse) {
    coordinator.cancelOwner(kExtensionId);
    emitInfo(pulse, kPulseSource, "FUZZ_RUN_CANCELLED", "Fuzz Lab leases cancelled",
             {"open_fuzz_lab"});
}

} // namespace zd::extensions
