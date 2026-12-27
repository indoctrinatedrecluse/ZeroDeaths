// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/git_heatmap.hpp"

#include "extensions/cli_exec.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <map>
#include <sstream>

namespace zd::extensions {

namespace {

bool parseYmdDays(const std::string& ymd, std::int64_t& daysOut) {
    int y = 0, m = 0, d = 0;
    if (std::sscanf(ymd.c_str(), "%4d-%2d-%2d", &y, &m, &d) != 3) return false;
    std::tm tm{};
    tm.tm_year = y - 1900;
    tm.tm_mon = m - 1;
    tm.tm_mday = d;
    tm.tm_hour = 12;
#ifdef _WIN32
    const std::time_t tt = _mkgmtime(&tm);
#else
    const std::time_t tt = timegm(&tm);
#endif
    if (tt < 0) return false;
    daysOut = static_cast<std::int64_t>(tt / 86400);
    return true;
}

std::string todayYmd() {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &now);
#else
    gmtime_r(&now, &tm);
#endif
    char buf[16]{};
    std::strftime(buf, sizeof(buf), "%Y-%m-%d", &tm);
    return buf;
}

} // namespace

void GitHeatmap::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Repo Churn & Contributor Heatmap";
    m.version = "1.0.0";
    m.kind = ExtensionKind::Analyzer;
    m.capabilities = {"vcs.read", "process.spawn"};
    m.requiresExtensions = {{"zd.vcs.jj", "", true, true}};
    m.provides = {"ui.git_heatmap"};
    m.ownsTargets = {"git_heatmap_panel"};
    m.priority = 53;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.git_heatmap";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "GIT_HEATMAP_READY";
        ev.title = "Git Churn Heatmap loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

GitHeatmapReport GitHeatmap::parseGitLogNumstat(const std::string& raw, const std::string& todayIso) {
    GitHeatmapReport rep;
    rep.ok = true;
    const std::string refDate = todayIso.empty() ? todayYmd() : todayIso;
    std::int64_t todayDays = 0;
    parseYmdDays(refDate, todayDays);

    std::map<std::string, FileChurnEntry> files;
    std::map<std::string, ContributorEntry> authors;
    std::string curAuthor;

    std::istringstream iss(raw);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;

        if (line.rfind("@@ZD@@", 0) == 0) {
            // Format: @@ZD@@<author>\x1f<YYYY-MM-DD>
            const std::string rest = line.substr(6);
            const std::size_t sep = rest.find('\x1f');
            if (sep == std::string::npos) continue;
            curAuthor = rest.substr(0, sep);
            const std::string dateStr = rest.substr(sep + 1);
            ++rep.totalCommits;
            auto& ae = authors[curAuthor];
            ae.author = curAuthor;
            ++ae.commits;

            std::int64_t cDays = 0;
            if (todayDays > 0 && parseYmdDays(dateStr, cDays)) {
                const std::int64_t age = todayDays - cDays;
                if (age >= 0 && age < 84) {
                    const std::size_t idx = static_cast<std::size_t>(83 - age);
                    ++rep.dailyCommits[idx];
                    rep.maxDailyCommits = std::max(rep.maxDailyCommits, rep.dailyCommits[idx]);
                }
            }
            continue;
        }

        // numstat line: <added>\t<deleted>\t<path>
        const std::size_t t1 = line.find('\t');
        if (t1 == std::string::npos) continue;
        const std::size_t t2 = line.find('\t', t1 + 1);
        if (t2 == std::string::npos) continue;

        const std::string addStr = line.substr(0, t1);
        const std::string delStr = line.substr(t1 + 1, t2 - t1 - 1);
        const std::string path = line.substr(t2 + 1);
        const int added = (addStr == "-") ? 0 : std::atoi(addStr.c_str());
        const int deleted = (delStr == "-") ? 0 : std::atoi(delStr.c_str());

        auto& fe = files[path];
        fe.path = path;
        ++fe.commits;
        fe.added += added;
        fe.deleted += deleted;

        if (!curAuthor.empty()) {
            auto& ae = authors[curAuthor];
            ae.added += added;
            ae.deleted += deleted;
        }
    }

    for (auto& [_, f] : files) rep.hotspots.push_back(std::move(f));
    std::sort(rep.hotspots.begin(), rep.hotspots.end(), [](const FileChurnEntry& a, const FileChurnEntry& b) {
        if (a.commits != b.commits) return a.commits > b.commits;
        return (a.added + a.deleted) > (b.added + b.deleted);
    });
    if (rep.hotspots.size() > 40) rep.hotspots.resize(40);

    for (auto& [_, a] : authors) rep.contributors.push_back(std::move(a));
    std::sort(rep.contributors.begin(), rep.contributors.end(), [](const ContributorEntry& a, const ContributorEntry& b) {
        return a.commits > b.commits;
    });
    return rep;
}

GitHeatmapReport GitHeatmap::analyzeRepo(const std::filesystem::path& repoRoot,
                                         const std::string& gitExe,
                                         zd::resolver::OperationCoordinator& coordinator,
                                         zd::events::EventHub* pulse,
                                         int maxCommits) const {
    GitHeatmapReport rep;
    if (repoRoot.empty() || gitExe.empty()) {
        rep.error = "Git executable or repository root missing.";
        return rep;
    }
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) { rep.error = "Heatmap analyzer busy."; return rep; }

    const auto proc = detail::runCliQuiet(
        repoRoot, gitExe,
        {"log", "-n", std::to_string(std::clamp(maxCommits, 10, 1000)),
         "--numstat", "--pretty=format:@@ZD@@%an%x1f%as"});
    coordinator.release(lease);

    if (!proc.started || proc.exitCode != 0) {
        rep.error = detail::trimCli(proc.stderrText.empty() ? "git log failed." : proc.stderrText);
        return rep;
    }
    rep = parseGitLogNumstat(proc.stdoutText);
    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.git_heatmap";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "GIT_HEATMAP_UPDATED";
        ev.title = "Heatmap analyzed " + std::to_string(rep.totalCommits) + " commits";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return rep;
}

} // namespace zd::extensions
