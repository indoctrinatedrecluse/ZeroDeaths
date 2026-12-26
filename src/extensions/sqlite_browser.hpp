// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

struct SqliteFileHeader {
    bool validSqlite = false;
    std::string headerText;
    std::uint32_t pageSize = 0;
    std::uint32_t pageCount = 0;
    std::uint64_t fileBytes = 0;
    std::uint32_t textEncoding = 0; // 1=UTF-8, 2=UTF-16LE, 3=UTF-16BE
    std::uint32_t userVersion = 0;
};

struct SqliteSchemaEntry {
    std::string name;
    std::string type; // table, index, view, trigger
    std::string sql;
};

struct SqliteQueryResult {
    bool ok = false;
    bool usedCli = false;
    std::string error;
    std::vector<std::string> columns;
    std::vector<std::vector<std::string>> rows;
};

/// SQLite & Local Database Browser (`zd.db.sqlite_browser`).
class SqliteBrowser {
  public:
    static constexpr const char* kExtensionId = "zd.db.sqlite_browser";

    void registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse = nullptr);

    /// Pure C++ parser for the 100-byte SQLite3 database header.
    static SqliteFileHeader inspectHeader(const std::filesystem::path& dbPath);

    /// Detects `sqlite3` CLI executable on PATH (empty if unavailable).
    static std::string findSqliteCli();

    /// Lists database schema entries (`sqlite_master`) via `sqlite3` CLI if present.
    SqliteQueryResult loadSchema(const std::filesystem::path& dbPath,
                                 zd::resolver::OperationCoordinator& coordinator,
                                 zd::events::EventHub* pulse = nullptr) const;

    /// Executes a SQL query via `sqlite3 -json` (or CSV fallback).
    SqliteQueryResult executeQuery(const std::filesystem::path& dbPath,
                                   const std::string& sql,
                                   zd::resolver::OperationCoordinator& coordinator,
                                   zd::events::EventHub* pulse = nullptr,
                                   int rowLimit = 200) const;

    /// Converts query result rows to RFC-4180 CSV text.
    static std::string toCsv(const SqliteQueryResult& res);

    /// Saves exported CSV/JSON atomically via WAL under ExclusiveWrite lease.
    bool exportCsv(const std::filesystem::path& outPath,
                   const SqliteQueryResult& res,
                   zd::preservation::PreservationService& preservation,
                   zd::resolver::OperationCoordinator& coordinator,
                   zd::events::EventHub* pulse = nullptr,
                   std::string* errorOut = nullptr) const;
};

} // namespace zd::extensions
