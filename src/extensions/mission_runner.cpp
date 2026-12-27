// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/mission_runner.hpp"

#include "ai/http_client.hpp"
#include "extensions/cli_exec.hpp"
#include "json.hpp"

#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>

namespace zd::extensions {

namespace {

using json = nlohmann::json;

std::string readFileUtf8(const std::filesystem::path& p, std::size_t maxBytes = 64 * 1024) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::string out(maxBytes, '\0');
    in.read(out.data(), static_cast<std::streamsize>(maxBytes));
    out.resize(static_cast<std::size_t>(in.gcount()));
    return out;
}

std::string tailLines(const std::string& text, std::size_t maxChars = 3500) {
    if (text.size() <= maxChars) return text;
    return "... [truncated]\n" + text.substr(text.size() - maxChars);
}

void emitMissionEvent(zd::events::EventHub* pulse,
                      zd::events::EventSeverity sev,
                      const std::string& code,
                      const std::string& title,
                      const std::string& msg,
                      const std::string& dedupKey = {}) {
    if (!pulse) return;
    zd::events::PulseEvent ev;
    ev.source = "ext.missions";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = sev;
    ev.code = code;
    ev.title = title;
    ev.message = msg;
    ev.dedupKey = dedupKey;
    ev.actions = {"inspect_extensions"};
    pulse->publish(std::move(ev));
}

std::string statusToStr(MissionStatus s) {
    switch (s) {
    case MissionStatus::Queued: return "Queued";
    case MissionStatus::CreatingWorktree: return "CreatingWorktree";
    case MissionStatus::Editing: return "Editing";
    case MissionStatus::Building: return "Building";
    case MissionStatus::Testing: return "Testing";
    case MissionStatus::Repairing: return "Repairing";
    case MissionStatus::ReadyForReview: return "ReadyForReview";
    case MissionStatus::Applied: return "Applied";
    case MissionStatus::Discarded: return "Discarded";
    case MissionStatus::Failed: return "Failed";
    case MissionStatus::Cancelled: return "Cancelled";
    }
    return "Queued";
}

MissionStatus strToStatus(const std::string& s) {
    if (s == "CreatingWorktree") return MissionStatus::CreatingWorktree;
    if (s == "Editing") return MissionStatus::Editing;
    if (s == "Building") return MissionStatus::Building;
    if (s == "Testing") return MissionStatus::Testing;
    if (s == "Repairing") return MissionStatus::Repairing;
    if (s == "ReadyForReview") return MissionStatus::ReadyForReview;
    if (s == "Applied") return MissionStatus::Applied;
    if (s == "Discarded") return MissionStatus::Discarded;
    if (s == "Failed") return MissionStatus::Failed;
    if (s == "Cancelled") return MissionStatus::Cancelled;
    return MissionStatus::Queued;
}

} // namespace

struct MissionLeaseGuard {
    zd::resolver::OperationCoordinator& coord;
    zd::resolver::LeaseToken token;
    MissionLeaseGuard(zd::resolver::OperationCoordinator& c, zd::resolver::LeaseToken t)
        : coord(c), token(t) {}
    ~MissionLeaseGuard() {
        if (token.valid()) coord.release(token);
    }
    MissionLeaseGuard(const MissionLeaseGuard&) = delete;
    MissionLeaseGuard& operator=(const MissionLeaseGuard&) = delete;
    bool valid() const { return token.valid(); }
};

const char* MissionRunner::statusLabel(MissionStatus status) {
    switch (status) {
    case MissionStatus::Queued: return "Queued";
    case MissionStatus::CreatingWorktree: return "Creating Worktree";
    case MissionStatus::Editing: return "AI Editing";
    case MissionStatus::Building: return "Building";
    case MissionStatus::Testing: return "Testing";
    case MissionStatus::Repairing: return "Self-Healing";
    case MissionStatus::ReadyForReview: return "Ready for Review";
    case MissionStatus::Applied: return "Applied";
    case MissionStatus::Discarded: return "Discarded";
    case MissionStatus::Failed: return "Failed";
    case MissionStatus::Cancelled: return "Cancelled";
    }
    return "Queued";
}

bool MissionRunner::isTerminal(MissionStatus status) {
    return status == MissionStatus::ReadyForReview ||
           status == MissionStatus::Applied ||
           status == MissionStatus::Discarded ||
           status == MissionStatus::Failed ||
           status == MissionStatus::Cancelled;
}

void MissionRunner::registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Autonomous Agent Worktree Mission Runner";
    m.version = "1.0.0";
    m.kind = ExtensionKind::AiProvider;
    m.capabilities = {"ai.agent", "workspace.worktree", "build.run", "test.run", "workspace.write"};
    m.requiresExtensions = {
        {"zd.vcs.jj", "", true, true},
        {"zd.build.cmake", "", true, true},
        {"zd.ai.chat", "", true, true},
    };
    m.provides = {"ai.missions", "ai.worktree_runner"};
    m.ownsTargets = {"missions_panel"};
    m.priority = 58;
    m.state = LifecycleState::Enabled;
    extMgr.upsertManifest(std::move(m));
    emitMissionEvent(pulse, zd::events::EventSeverity::Info, "EXT_LOADED",
                     "Agent Worktree Mission Runner ready",
                     "Closed-loop Build -> Test -> Self-Heal missions registered.",
                     "ext.missions.loaded");
}

bool MissionRunner::resolveSafeWorktreePath(const std::filesystem::path& worktreeRoot,
                                            const std::string& relPath,
                                            std::filesystem::path& outFull) {
    if (worktreeRoot.empty() || relPath.empty()) return false;
    if (relPath.find(':') != std::string::npos || relPath.find('\0') != std::string::npos) return false;
    std::string norm = relPath;
    std::replace(norm.begin(), norm.end(), '\\', '/');
    const std::filesystem::path rel(norm);
    if (rel.is_absolute() || rel.has_root_name() || rel.has_root_directory()) return false;
    for (const auto& part : rel) {
        if (part == "..") return false;
    }
    std::error_code ec;
    std::filesystem::path rootCanon = std::filesystem::weakly_canonical(worktreeRoot, ec);
    if (ec || rootCanon.empty()) rootCanon = worktreeRoot.lexically_normal();
    const auto candidate = (worktreeRoot / rel).lexically_normal();
    std::filesystem::path candCanon = std::filesystem::weakly_canonical(candidate, ec);
    if (ec || candCanon.empty()) candCanon = candidate;
    const std::string rootStr = rootCanon.generic_string();
    const std::string fullStr = candCanon.generic_string();
    if (rootStr.empty() || fullStr.size() <= rootStr.size()) return false;
    if (fullStr.compare(0, rootStr.size(), rootStr) != 0) return false;
    if (rootStr.back() != '/' && fullStr[rootStr.size()] != '/') return false;
    outFull = candidate;
    return true;
}

std::vector<MissionEdit> MissionRunner::parseModelEdits(const std::string& modelOutput) {
    std::vector<MissionEdit> edits;

    // 1. Try delimited blocks: <<<FILE:path>>> ... <<<END>>>
    const std::string kOpen = "<<<FILE:";
    const std::string kOpenEnd = ">>>";
    const std::string kClose = "<<<END>>>";
    std::size_t pos = 0;
    while ((pos = modelOutput.find(kOpen, pos)) != std::string::npos) {
        const std::size_t nameStart = pos + kOpen.size();
        const std::size_t nameEnd = modelOutput.find(kOpenEnd, nameStart);
        if (nameEnd == std::string::npos) break;
        std::string relPath = detail::trimCli(modelOutput.substr(nameStart, nameEnd - nameStart));
        std::size_t bodyStart = nameEnd + kOpenEnd.size();
        if (bodyStart < modelOutput.size() && modelOutput[bodyStart] == '\r') ++bodyStart;
        if (bodyStart < modelOutput.size() && modelOutput[bodyStart] == '\n') ++bodyStart;
        const std::size_t bodyEnd = modelOutput.find(kClose, bodyStart);
        if (bodyEnd == std::string::npos) break;
        std::string content = modelOutput.substr(bodyStart, bodyEnd - bodyStart);
        if (!content.empty() && content.back() == '\n') content.pop_back();
        if (!content.empty() && content.back() == '\r') content.pop_back();
        if (!relPath.empty()) edits.push_back({std::move(relPath), std::move(content)});
        pos = bodyEnd + kClose.size();
    }
    if (!edits.empty()) return edits;

    // 2. Fallback: JSON payload {"edits":[{"path":"...","content":"..."}]} (even inside ```json fences)
    const std::size_t jStart = modelOutput.find('{');
    const std::size_t jEnd = modelOutput.rfind('}');
    if (jStart != std::string::npos && jEnd != std::string::npos && jEnd > jStart) {
        json j = json::parse(modelOutput.substr(jStart, jEnd - jStart + 1), nullptr, false);
        if (!j.is_discarded() && j.is_object() && j.contains("edits") && j["edits"].is_array()) {
            for (const auto& e : j["edits"]) {
                if (!e.is_object()) continue;
                const std::string p = e.value("path", std::string{});
                const std::string c = e.value("content", std::string{});
                if (!p.empty()) edits.push_back({p, c});
            }
        }
    }
    return edits;
}

std::string MissionRunner::buildMissionPrompt(
    const MissionRecord& mission,
    const std::vector<std::pair<std::string, std::string>>& seedFileContents,
    const std::vector<zd::build::CompilerDiagnostic>& buildErrors,
    const std::vector<zd::quality::TestCaseResult>& failedTests,
    const std::string& rawBuildTail) {
    std::ostringstream oss;
    oss << "You are an autonomous C/C++ coding agent operating in an isolated workspace.\n"
        << "TASK: " << mission.prompt << "\n"
        << "ROUND: " << mission.currentRound << " / " << mission.maxRepairRounds << "\n\n"
        << "OUTPUT FORMAT (strictly follow):\n"
        << "Emit complete updated file contents for each file you create or edit using:\n"
        << "<<<FILE:relative/path.cpp>>>\n<full file contents>\n<<<END>>>\n"
        << "Do NOT include prose outside the blocks.\n\n";

    if (!seedFileContents.empty()) {
        oss << "=== CURRENT FILES ===\n";
        for (const auto& [rel, content] : seedFileContents) {
            oss << "--- " << rel << " ---\n" << content << "\n";
        }
        oss << "\n";
    }
    if (!buildErrors.empty()) {
        oss << "=== COMPILER / BUILD ERRORS ===\n";
        for (std::size_t i = 0; i < std::min<std::size_t>(buildErrors.size(), 25); ++i) {
            const auto& d = buildErrors[i];
            oss << d.file << ":" << d.line << ":" << d.column << " [" << d.severity << "] " << d.message << "\n";
        }
        oss << "\n";
    }
    if (!failedTests.empty()) {
        oss << "=== FAILING TESTS ===\n";
        for (std::size_t i = 0; i < std::min<std::size_t>(failedTests.size(), 20); ++i) {
            const auto& t = failedTests[i];
            oss << "- " << t.name << ": " << t.failureMessage << "\n";
        }
        oss << "\n";
    }
    if (!rawBuildTail.empty() && buildErrors.empty()) {
        oss << "=== BUILD LOG TAIL ===\n" << tailLines(rawBuildTail, 2000) << "\n";
    }
    return oss.str();
}

std::string MissionRunner::buildUniqueId() {
    return "mission-" + std::to_string(nextSeq_++);
}

std::string MissionRunner::enqueueMission(const std::string& title,
                                          const std::string& prompt,
                                          const std::string& providerId,
                                          const std::string& modelName,
                                          int maxRepairRounds,
                                          zd::events::EventHub* pulse) {
    std::string id;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        id = buildUniqueId();
        MissionRecord rec;
        rec.id = id;
        rec.title = title.empty() ? "Agent Mission" : title;
        rec.prompt = prompt;
        rec.providerId = providerId;
        rec.modelName = modelName;
        rec.maxRepairRounds = std::clamp(maxRepairRounds, 1, 12);
        rec.status = MissionStatus::Queued;
        rec.auditLog.push_back({"system", "Mission queued", rec.prompt, true});
        missions_.push_back(std::move(rec));
        cancelFlags_[id] = std::make_shared<std::atomic<bool>>(false);
    }
    emitMissionEvent(pulse, zd::events::EventSeverity::Info, "MISSION_QUEUED",
                     "Queued mission: " + title, id);
    return id;
}

void MissionRunner::requestCancel(const std::string& missionId) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = cancelFlags_.find(missionId);
    if (it == cancelFlags_.end()) {
        const bool exists = std::any_of(missions_.begin(), missions_.end(),
                                        [&](const auto& m) { return m.id == missionId; });
        if (!exists) return;
        it = cancelFlags_.emplace(missionId, std::make_shared<std::atomic<bool>>(false)).first;
    }
    if (it->second) it->second->store(true);
}

void MissionRunner::setStatus(const std::string& id, MissionStatus st) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& m : missions_) {
        if (m.id == id) {
            m.status = st;
            break;
        }
    }
}

void MissionRunner::appendLog(const std::string& id, MissionLogEntry entry) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& m : missions_) {
        if (m.id == id) {
            m.auditLog.push_back(std::move(entry));
            break;
        }
    }
}

bool MissionRunner::executeMission(const std::string& missionId,
                                   const MissionRunConfig& cfg,
                                   zd::vcs::WorkspaceManager& vcs,
                                   zd::preservation::PreservationService& preservation,
                                   zd::resolver::OperationCoordinator& coordinator,
                                   zd::events::EventHub* pulse,
                                   std::function<std::string(const std::string& prompt, std::string& errOut)> llmOverride) {
    std::shared_ptr<std::atomic<bool>> cancel;
    MissionRecord snap;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = std::find_if(missions_.begin(), missions_.end(),
                               [&](const auto& m) { return m.id == missionId; });
        if (it == missions_.end()) return false;
        snap = *it;
        cancel = cancelFlags_[missionId];
        if (!cancel) {
            cancel = std::make_shared<std::atomic<bool>>(false);
            cancelFlags_[missionId] = cancel;
        }
    }
    auto isCancelled = [&]() { return cancel && cancel->load(); };

    // 1. Create isolated worktree
    setStatus(missionId, MissionStatus::CreatingWorktree);
    const std::string wsName = "zd-" + missionId;
    const auto wtPath = cfg.primaryRoot.parent_path() /
                        (cfg.primaryRoot.filename().string() + "-" + wsName);
    MissionLeaseGuard wtLease(coordinator,
                              coordinator.tryAcquire("worktree:" + missionId, kExtensionId,
                                                     zd::resolver::LeaseMode::ExclusiveLifecycle));
    if (!wtLease.valid()) {
        setStatus(missionId, MissionStatus::Failed);
        appendLog(missionId, {"worktree", "Worktree lease unavailable (mission already running)", "", false});
        return false;
    }
    const auto wtRes = vcs.createWorkspace(wsName, wtPath, zd::vcs::WorkspaceRole::Agent);
    if (!wtRes.ok) {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& m : missions_) {
            if (m.id == missionId) {
                m.status = MissionStatus::Failed;
                m.lastError = "Worktree creation failed: " + wtRes.stderrText;
                m.auditLog.push_back({"worktree", "Failed to create worktree", wtRes.stderrText, false});
            }
        }
        emitMissionEvent(pulse, zd::events::EventSeverity::Error, "MISSION_FAILED",
                         "Mission worktree failed: " + snap.title, wtRes.stderrText);
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& m : missions_) {
            if (m.id == missionId) {
                m.worktreePath = wtPath;
                m.branchOrWorkspaceName = wsName;
                m.auditLog.push_back({"worktree", "Isolated worktree ready", wtPath.string(), true});
            }
        }
    }

    std::vector<zd::build::CompilerDiagnostic> lastBuildErrors;
    std::vector<zd::quality::TestCaseResult> lastFailedTests;
    std::string lastRawBuildTail;
    std::set<std::string> touchedSet;

    const int maxRounds = std::clamp(cfg.maxRepairRounds, 1, 12);
    for (int round = 1; round <= maxRounds; ++round) {
        if (isCancelled()) {
            setStatus(missionId, MissionStatus::Cancelled);
            appendLog(missionId, {"system", "Cancelled by user", "", false});
            return false;
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (auto& m : missions_) {
                if (m.id == missionId) m.currentRound = round;
            }
        }

        // 2. Edit / Self-Heal step
        setStatus(missionId, round == 1 ? MissionStatus::Editing : MissionStatus::Repairing);
        std::vector<std::pair<std::string, std::string>> seedContents;
        std::set<std::string> contextSet(cfg.contextFiles.begin(), cfg.contextFiles.end());
        for (const auto& t : touchedSet) contextSet.insert(t);
        for (const auto& rel : contextSet) {
            std::filesystem::path full;
            if (resolveSafeWorktreePath(wtPath, rel, full) && std::filesystem::is_regular_file(full)) {
                seedContents.emplace_back(rel, readFileUtf8(full, 24 * 1024));
            }
        }

        MissionRecord curSnap;
        findMission(missionId, curSnap);
        const std::string prompt = buildMissionPrompt(curSnap, seedContents, lastBuildErrors,
                                                      lastFailedTests, lastRawBuildTail);

        std::string llmErr;
        std::string replyText;
        if (llmOverride) {
            replyText = llmOverride(prompt, llmErr);
        } else {
            const auto resp = zd::ai::AiHttpClient::sendPromptWithKey(
                cfg.provider, cfg.model, prompt, cfg.apiKey, cfg.endpointOverride, 60);
            if (!resp.ok) {
                llmErr = resp.error;
            } else {
                const std::string raw = zd::ai::AiHttpClient::extractResponseText(cfg.provider.kind, resp.body);
                std::string reasoning;
                zd::ai::AiHttpClient::splitReasoningAndAnswer(raw, reasoning, replyText);
            }
        }
        if (!llmErr.empty()) {
            appendLog(missionId, {round == 1 ? "edit" : "repair", "AI request failed", llmErr, false});
            setStatus(missionId, MissionStatus::Failed);
            std::lock_guard<std::mutex> lock(mutex_);
            for (auto& m : missions_) {
                if (m.id == missionId) m.lastError = llmErr;
            }
            emitMissionEvent(pulse, zd::events::EventSeverity::Error, "MISSION_FAILED",
                             "Mission AI error: " + snap.title, llmErr);
            return false;
        }

        const auto edits = parseModelEdits(replyText);
        if (edits.empty()) {
            appendLog(missionId, {round == 1 ? "edit" : "repair", "No structured file edits returned",
                                  tailLines(replyText, 400), false});
            if (round == maxRounds) {
                setStatus(missionId, MissionStatus::Failed);
                return false;
            }
            lastRawBuildTail = "Previous reply contained no <<<FILE:path>>> ... <<<END>>> blocks.";
            continue;
        }

        int applied = 0;
        for (const auto& e : edits) {
            std::filesystem::path dst;
            if (!resolveSafeWorktreePath(wtPath, e.relPath, dst)) {
                appendLog(missionId, {"edit", "Blocked unsafe path: " + e.relPath, "", false});
                continue;
            }
            auto fLease = coordinator.tryAcquire("wtfs:" + dst.generic_string(), kExtensionId,
                                                 zd::resolver::LeaseMode::ExclusiveWrite);
            const auto sr = preservation.atomicSave(dst, e.content, "mission:" + missionId);
            if (fLease.valid()) coordinator.release(fLease);
            if (sr.ok) {
                std::string norm = e.relPath;
                std::replace(norm.begin(), norm.end(), '\\', '/');
                touchedSet.insert(norm);
                ++applied;
            }
        }
        appendLog(missionId, {round == 1 ? "edit" : "repair",
                              "Round " + std::to_string(round) + ": wrote " + std::to_string(applied) + " file(s)",
                              "", applied > 0});

        // 3. Build inside isolated worktree
        if (isCancelled()) {
            setStatus(missionId, MissionStatus::Cancelled);
            return false;
        }
        setStatus(missionId, MissionStatus::Building);
        const auto buildDir = wtPath / cfg.buildSubdir;
        if (!cfg.configurePreset.empty() && !std::filesystem::exists(buildDir / "build.ninja")) {
            (void)detail::runCliQuiet(wtPath, cfg.cmakeExe, {"--preset", cfg.configurePreset}, 120000);
        }
        const auto bldOut = detail::runCliQuiet(wtPath, cfg.cmakeExe,
                                                {"--build", buildDir.string()}, 180000);
        lastBuildErrors.clear();
        const std::string combinedBld = bldOut.stdoutText + "\n" + bldOut.stderrText;
        std::istringstream bss(combinedBld);
        std::string bline;
        while (std::getline(bss, bline)) {
            if (auto d = zd::build::CMakeProjectProvider::parseDiagnosticLine(bline)) {
                if (d->severity == "error") lastBuildErrors.push_back(std::move(*d));
            }
        }
        const bool buildOk = bldOut.started && bldOut.exitCode == 0;
        lastRawBuildTail = buildOk ? "" : tailLines(combinedBld, 2400);
        appendLog(missionId, {"build",
                              buildOk ? "Build passed" : ("Build failed (exit " + std::to_string(bldOut.exitCode) + ")"),
                              buildOk ? "" : tailLines(combinedBld, 800),
                              buildOk});

        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (auto& m : missions_) {
                if (m.id == missionId) {
                    m.buildPassed = buildOk;
                    m.touchedFiles.assign(touchedSet.begin(), touchedSet.end());
                }
            }
        }

        if (!buildOk) continue;

        // 4. Test inside isolated worktree
        if (isCancelled()) {
            setStatus(missionId, MissionStatus::Cancelled);
            return false;
        }
        setStatus(missionId, MissionStatus::Testing);
        const auto tstOut = detail::runCliQuiet(wtPath, cfg.ctestExe,
                                                {"--test-dir", buildDir.string(), "--output-on-failure"},
                                                120000);
        const std::string combinedTst = tstOut.stdoutText + "\n" + tstOut.stderrText;
        const auto parsedTests = zd::quality::QualityTools::parseCtestOutput(combinedTst);
        lastFailedTests.clear();
        int passCnt = 0, failCnt = 0;
        for (const auto& t : parsedTests) {
            if (t.passed) ++passCnt;
            else {
                ++failCnt;
                lastFailedTests.push_back(t);
            }
        }
        const bool testsOk = tstOut.started && tstOut.exitCode == 0 && failCnt == 0;
        appendLog(missionId, {"test",
                              testsOk ? ("Tests passed (" + std::to_string(passCnt) + ")")
                                      : ("Tests failed (" + std::to_string(failCnt) + " failed)"),
                              testsOk ? "" : tailLines(combinedTst, 800),
                              testsOk});

        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (auto& m : missions_) {
                if (m.id == missionId) {
                    m.testsPassed = testsOk;
                    m.testsPassedCount = passCnt;
                    m.testsFailedCount = failCnt;
                    m.touchedFiles.assign(touchedSet.begin(), touchedSet.end());
                }
            }
        }

        if (testsOk) {
            setStatus(missionId, MissionStatus::ReadyForReview);
            emitMissionEvent(pulse, zd::events::EventSeverity::Info, "MISSION_READY",
                             "Mission verified & ready: " + snap.title,
                             std::to_string(touchedSet.size()) + " file(s) changed, build & tests green.");
            return true;
        }
        lastRawBuildTail = tailLines(combinedTst, 2400);
    }

    // Exhausted repair rounds — leave worktree intact so user can inspect partial patch
    setStatus(missionId, MissionStatus::ReadyForReview);
    appendLog(missionId, {"system", "Reached max repair rounds (" + std::to_string(maxRounds) + ")",
                          "Patch preserved for manual inspection.", false});
    emitMissionEvent(pulse, zd::events::EventSeverity::Warning, "MISSION_CEILING",
                     "Mission reached repair ceiling: " + snap.title,
                     "Review partial patch in Diff Canvas or discard worktree.");
    return false;
}

std::vector<zd::diff::FileDiffDocument> MissionRunner::collectMissionDiffs(
    const std::string& missionId,
    const std::filesystem::path& primaryRoot) const {
    MissionRecord rec;
    if (!findMission(missionId, rec)) return {};
    std::vector<zd::diff::FileDiffDocument> docs;
    for (const auto& rel : rec.touchedFiles) {
        std::filesystem::path wtFile, prFile;
        if (!resolveSafeWorktreePath(rec.worktreePath, rel, wtFile)) continue;
        if (!resolveSafeWorktreePath(primaryRoot, rel, prFile)) continue;
        const std::string beforeText = std::filesystem::is_regular_file(prFile) ? readFileUtf8(prFile, 512 * 1024) : "";
        const std::string afterText = std::filesystem::is_regular_file(wtFile) ? readFileUtf8(wtFile, 512 * 1024) : "";
        zd::diff::FileDiffDocument doc;
        doc.relativePath = rel;
        doc.statusBadge = beforeText.empty() ? "A" : (afterText.empty() ? "D" : "M");
        doc.hunks = zd::diff::DiffEngine::computeLineDiff(beforeText, afterText);
        doc.stats = zd::diff::DiffEngine::computeStats(doc.hunks);
        docs.push_back(std::move(doc));
    }
    return docs;
}

bool MissionRunner::applyMissionToPrimary(const std::string& missionId,
                                          const std::filesystem::path& primaryRoot,
                                          zd::preservation::PreservationService& preservation,
                                          zd::resolver::OperationCoordinator& coordinator,
                                          zd::events::EventHub* pulse,
                                          std::string* errorOut) {
    MissionRecord rec;
    if (!findMission(missionId, rec)) {
        if (errorOut) *errorOut = "Mission not found.";
        return false;
    }
    auto lease = coordinator.tryAcquire("mission.apply", kExtensionId,
                                        zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Another apply operation is currently in progress.";
        return false;
    }
    std::size_t applied = 0;
    for (const auto& rel : rec.touchedFiles) {
        std::filesystem::path wtFile, prFile;
        if (!resolveSafeWorktreePath(rec.worktreePath, rel, wtFile) ||
            !resolveSafeWorktreePath(primaryRoot, rel, prFile)) {
            continue;
        }
        if (!std::filesystem::is_regular_file(wtFile)) continue;
        const std::string content = readFileUtf8(wtFile, 64 * 1024 * 1024);
        const auto sr = preservation.atomicSave(prFile, content, "mission-apply:" + missionId);
        if (!sr.ok) {
            coordinator.release(lease);
            if (errorOut) *errorOut = "Failed applying " + rel + ": " + sr.error;
            return false;
        }
        ++applied;
    }
    coordinator.release(lease);
    setStatus(missionId, MissionStatus::Applied);
    appendLog(missionId, {"apply", "Applied " + std::to_string(applied) + " file(s) to primary workspace (WAL)", "", true});
    emitMissionEvent(pulse, zd::events::EventSeverity::Info, "MISSION_APPLIED",
                     "Applied mission: " + rec.title,
                     std::to_string(applied) + " file(s) landed atomically into primary workspace.");
    return true;
}

bool MissionRunner::discardMission(const std::string& missionId,
                                   zd::vcs::WorkspaceManager& vcs,
                                   zd::resolver::OperationCoordinator& coordinator,
                                   zd::events::EventHub* pulse,
                                   std::string* errorOut) {
    MissionRecord rec;
    if (!findMission(missionId, rec)) {
        if (errorOut) *errorOut = "Mission not found.";
        return false;
    }
    auto lease = coordinator.tryAcquire("worktree:" + missionId, kExtensionId,
                                        zd::resolver::LeaseMode::ExclusiveLifecycle);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Mission worktree is busy (mission may still be running).";
        return false;
    }
    if (!rec.worktreePath.empty()) {
        zd::vcs::WorkspaceInfo info;
        info.name = rec.branchOrWorkspaceName;
        info.path = rec.worktreePath;
        info.role = zd::vcs::WorkspaceRole::Agent;
        const auto res = vcs.removeWorkspace(info);
        if (!res.ok && errorOut) *errorOut = res.stderrText;
    }
    if (lease.valid()) coordinator.release(lease);
    setStatus(missionId, MissionStatus::Discarded);
    appendLog(missionId, {"system", "Mission worktree discarded", "", true});
    emitMissionEvent(pulse, zd::events::EventSeverity::Info, "MISSION_DISCARDED",
                     "Discarded mission: " + rec.title, missionId);
    return true;
}

std::vector<MissionRecord> MissionRunner::missions() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return missions_;
}

bool MissionRunner::findMission(const std::string& id, MissionRecord& out) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& m : missions_) {
        if (m.id == id) {
            out = m;
            return true;
        }
    }
    return false;
}

bool MissionRunner::removeMissionRecord(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto oldSz = missions_.size();
    missions_.erase(std::remove_if(missions_.begin(), missions_.end(),
                                   [&](const auto& m) { return m.id == id; }),
                    missions_.end());
    cancelFlags_.erase(id);
    return missions_.size() != oldSz;
}

bool MissionRunner::saveToFile(const std::filesystem::path& path,
                               zd::preservation::PreservationService& preservation,
                               zd::resolver::OperationCoordinator& coordinator,
                               zd::events::EventHub* pulse,
                               std::string* errorOut) const {
    auto lease = coordinator.tryAcquire("store:missions", kExtensionId,
                                        zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Missions store busy.";
        return false;
    }
    json arr = json::array();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& m : missions_) {
            json logs = json::array();
            for (const auto& l : m.auditLog) {
                logs.push_back({{"stage", l.stage}, {"summary", l.summary}, {"detail", l.detail}, {"ok", l.ok}});
            }
            arr.push_back({
                {"id", m.id},
                {"title", m.title},
                {"prompt", m.prompt},
                {"worktreePath", m.worktreePath.generic_string()},
                {"branchOrWorkspaceName", m.branchOrWorkspaceName},
                {"providerId", m.providerId},
                {"modelName", m.modelName},
                {"maxRepairRounds", m.maxRepairRounds},
                {"currentRound", m.currentRound},
                {"status", statusToStr(m.status)},
                {"buildPassed", m.buildPassed},
                {"testsPassed", m.testsPassed},
                {"testsPassedCount", m.testsPassedCount},
                {"testsFailedCount", m.testsFailedCount},
                {"lastError", m.lastError},
                {"touchedFiles", m.touchedFiles},
                {"auditLog", std::move(logs)},
            });
        }
    }
    const auto sr = preservation.atomicSave(path, json{{"nextSeq", nextSeq_}, {"missions", std::move(arr)}}.dump(2),
                                            "missions-save");
    coordinator.release(lease);
    if (!sr.ok) {
        if (errorOut) *errorOut = sr.error;
        emitMissionEvent(pulse, zd::events::EventSeverity::Error, "SAVE_FAILED",
                         "Failed saving missions.json", sr.error);
        return false;
    }
    return true;
}

bool MissionRunner::loadFromFile(const std::filesystem::path& path) {
    const std::string text = readFileUtf8(path, 2 * 1024 * 1024);
    if (text.empty()) return false;
    json j = json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    nextSeq_ = j.value("nextSeq", std::uint64_t{1});
    missions_.clear();
    if (j.contains("missions") && j["missions"].is_array()) {
        for (const auto& item : j["missions"]) {
            if (!item.is_object()) continue;
            MissionRecord m;
            m.id = item.value("id", std::string{});
            m.title = item.value("title", std::string{});
            m.prompt = item.value("prompt", std::string{});
            m.worktreePath = item.value("worktreePath", std::string{});
            m.branchOrWorkspaceName = item.value("branchOrWorkspaceName", std::string{});
            m.providerId = item.value("providerId", std::string{});
            m.modelName = item.value("modelName", std::string{});
            m.maxRepairRounds = item.value("maxRepairRounds", 5);
            m.currentRound = item.value("currentRound", 0);
            m.status = strToStatus(item.value("status", std::string{"Queued"}));
            m.buildPassed = item.value("buildPassed", false);
            m.testsPassed = item.value("testsPassed", false);
            m.testsPassedCount = item.value("testsPassedCount", 0);
            m.testsFailedCount = item.value("testsFailedCount", 0);
            m.lastError = item.value("lastError", std::string{});
            if (item.contains("touchedFiles") && item["touchedFiles"].is_array()) {
                for (const auto& f : item["touchedFiles"]) {
                    if (f.is_string()) m.touchedFiles.push_back(f.get<std::string>());
                }
            }
            if (item.contains("auditLog") && item["auditLog"].is_array()) {
                for (const auto& l : item["auditLog"]) {
                    if (!l.is_object()) continue;
                    m.auditLog.push_back({l.value("stage", ""), l.value("summary", ""),
                                          l.value("detail", ""), l.value("ok", true)});
                }
            }
            missions_.push_back(std::move(m));
        }
    }
    return true;
}

} // namespace zd::extensions
