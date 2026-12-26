// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/sqlite_browser.hpp"

#include "extensions/cli_exec.hpp"
#include "json.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <sstream>

namespace zd::extensions {

namespace {

using json = nlohmann::json;

void emitSqliteEvent(zd::events::EventHub* pulse,
                     zd::events::EventSeverity sev,
                     const std::string& code,
                     const std::string& title,
                     const std::string& msg,
                     const std::string& dedupKey = {}) {
    if (!pulse) return;
    zd::events::PulseEvent ev;
    ev.source = "ext.sqlite_browser";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = sev;
    ev.code = code;
    ev.title = title;
    ev.message = msg;
    ev.dedupKey = dedupKey;
    ev.actions = {"inspect_extensions"};
    pulse->publish(std::move(ev));
}

std::uint16_t readBe16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(p[0]) << 8) | p[1]);
}

std::uint32_t readBe32(const std::uint8_t* p) {
    return (static_cast<std::uint32_t>(p[0]) << 24) |
           (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) |
           static_cast<std::uint32_t>(p[3]);
}

std::string csvEscape(const std::string& s) {
    if (s.find_first_of(",\"\r\n") == std::string::npos) return s;
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') out += "\"\"";
        else out.push_back(c);
    }
    out.push_back('"');
    return out;
}

} // namespace

void SqliteBrowser::registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "SQLite & Local Database Browser";
    m.version = "1.0.0";
    m.kind = ExtensionKind::ToolIntegration;
    m.capabilities = {"workspace.read", "db.inspect", "workspace.write"};
    m.provides = {"db.sqlite", "db.query_runner"};
    m.ownsTargets = {"sqlite_browser_panel"};
    m.priority = 54;
    m.state = LifecycleState::Enabled;
    extMgr.upsertManifest(std::move(m));

    emitSqliteEvent(pulse, zd::events::EventSeverity::Info, "SQLITE_READY",
                    "SQLite & Local DB Browser loaded",
                    "Inspect SQLite3 headers, browse schemas, run queries, and export CSV via WAL.",
                    "ext.sqlite_browser.ready");
}

SqliteFileHeader SqliteBrowser::inspectHeader(const std::filesystem::path& dbPath) {
    SqliteFileHeader h;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(dbPath, ec)) return h;
    h.fileBytes = std::filesystem::file_size(dbPath, ec);

    std::ifstream in(dbPath, std::ios::binary);
    if (!in) return h;
    std::array<std::uint8_t, 100> buf{};
    in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    if (in.gcount() < 100) return h;

    h.headerText.assign(reinterpret_cast<const char*>(buf.data()), 16);
    if (h.headerText.rfind("SQLite format 3", 0) == 0) {
        h.validSqlite = true;
        const std::uint32_t rawPage = readBe16(buf.data() + 16);
        h.pageSize = (rawPage == 1) ? 65536u : rawPage;
        h.pageCount = readBe32(buf.data() + 28);
        if (h.pageCount == 0 && h.pageSize > 0) {
            h.pageCount = static_cast<std::uint32_t>(h.fileBytes / h.pageSize);
        }
        h.textEncoding = readBe32(buf.data() + 56);
        h.userVersion = readBe32(buf.data() + 60);
    }
    return h;
}

std::string SqliteBrowser::findSqliteCli() {
#ifdef _WIN32
    const auto r = detail::runCliQuiet({}, "where", {"sqlite3"}, 3000);
#else
    const auto r = detail::runCliQuiet({}, "which", {"sqlite3"}, 3000);
#endif
    if (!r.started || r.exitCode != 0) return {};
    std::istringstream iss(r.stdoutText);
    std::string line;
    if (std::getline(iss, line)) {
        return detail::trimCli(line);
    }
    return {};
}

SqliteQueryResult SqliteBrowser::loadSchema(const std::filesystem::path& dbPath,
                                            zd::resolver::OperationCoordinator& coordinator,
                                            zd::events::EventHub* pulse) const {
    return executeQuery(
        dbPath,
        "SELECT type, name, sql FROM sqlite_master WHERE sql IS NOT NULL ORDER BY type, name;",
        coordinator, pulse, 200);
}

SqliteQueryResult SqliteBrowser::executeQuery(const std::filesystem::path& dbPath,
                                              const std::string& sql,
                                              zd::resolver::OperationCoordinator& coordinator,
                                              zd::events::EventHub* pulse,
                                              int rowLimit) const {
    SqliteQueryResult res;
    if (dbPath.empty() || sql.empty()) {
        res.error = "Database path and SQL query must be non-empty.";
        return res;
    }

    const auto lease = coordinator.tryAcquire("ext:sqlite_browser:read", kExtensionId,
                                              zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) {
        res.error = "Database read lease is busy.";
        return res;
    }

    const std::string cli = findSqliteCli();
    if (cli.empty()) {
        coordinator.release(lease);
        res.error = "sqlite3 CLI not found on PATH. Header inspection works offline; install sqlite3 to run SQL queries.";
        emitSqliteEvent(pulse, zd::events::EventSeverity::Warning, "SQLITE_CLI_MISSING",
                        "sqlite3 CLI unavailable", res.error, "ext.sqlite_browser.nocli");
        return res;
    }

    res.usedCli = true;
    const auto out = detail::runCliQuiet(dbPath.parent_path(), cli,
                                         {"-readonly", "-json", dbPath.string(), sql}, 15000);
    coordinator.release(lease);

    if (!out.started || out.exitCode != 0) {
        res.error = out.stderrText.empty() ? "sqlite3 query failed." : detail::trimCli(out.stderrText);
        emitSqliteEvent(pulse, zd::events::EventSeverity::Error, "SQLITE_QUERY_FAILED",
                        "SQLite query failed", res.error);
        return res;
    }

    const std::string trimmed = detail::trimCli(out.stdoutText);
    if (trimmed.empty()) {
        res.ok = true;
        return res;
    }

    json doc = json::parse(trimmed, nullptr, false);
    if (doc.is_discarded() || !doc.is_array()) {
        res.ok = true;
        res.columns = {"output"};
        res.rows.push_back({trimmed});
        return res;
    }

    int count = 0;
    for (const auto& obj : doc) {
        if (!obj.is_object()) continue;
        if (res.columns.empty()) {
            for (auto it = obj.begin(); it != obj.end(); ++it) {
                res.columns.push_back(it.key());
            }
        }
        std::vector<std::string> row;
        row.reserve(res.columns.size());
        for (const auto& col : res.columns) {
            if (!obj.contains(col) || obj[col].is_null()) row.push_back("NULL");
            else if (obj[col].is_string()) row.push_back(obj[col].get<std::string>());
            else row.push_back(obj[col].dump());
        }
        res.rows.push_back(std::move(row));
        if (++count >= std::max(1, rowLimit)) break;
    }
    res.ok = true;
    return res;
}

std::string SqliteBrowser::toCsv(const SqliteQueryResult& res) {
    std::ostringstream ss;
    for (std::size_t i = 0; i < res.columns.size(); ++i) {
        if (i > 0) ss << ',';
        ss << csvEscape(res.columns[i]);
    }
    ss << '\n';
    for (const auto& row : res.rows) {
        for (std::size_t i = 0; i < row.size(); ++i) {
            if (i > 0) ss << ',';
            ss << csvEscape(row[i]);
        }
        ss << '\n';
    }
    return ss.str();
}

bool SqliteBrowser::exportCsv(const std::filesystem::path& outPath,
                              const SqliteQueryResult& res,
                              zd::preservation::PreservationService& preservation,
                              zd::resolver::OperationCoordinator& coordinator,
                              zd::events::EventHub* pulse,
                              std::string* errorOut) const {
    const auto lease = coordinator.tryAcquire("ext:sqlite_browser:export", kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        const std::string msg = "SQLite export lease busy.";
        if (errorOut) *errorOut = msg;
        return false;
    }
    const auto saveRes = preservation.atomicSave(outPath, toCsv(res), "sqlite_csv_export");
    coordinator.release(lease);
    if (!saveRes.ok) {
        if (errorOut) *errorOut = saveRes.error;
        emitSqliteEvent(pulse, zd::events::EventSeverity::Error, "SQLITE_EXPORT_FAILED",
                        "CSV export failed", saveRes.error);
        return false;
    }
    emitSqliteEvent(pulse, zd::events::EventSeverity::Success, "SQLITE_EXPORT_OK",
                    "Exported query CSV", outPath.generic_string() + " saved atomically via WAL.");
    return true;
}

} // namespace zd::extensions
