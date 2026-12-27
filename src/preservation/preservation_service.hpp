// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace zd::preservation {

struct SnapshotRecord {
    std::uint64_t id = 0;
    std::int64_t unixTimestampMs = 0;
    std::string sourcePath; // original file path
    std::string reason;     // e.g. "save", "checkpoint", "pre-refactor"
    std::string blobFile;   // relative to history root
    std::uint64_t sizeBytes = 0;
};

struct SaveResult {
    bool ok = false;
    std::string error;
    std::optional<SnapshotRecord> backupSnapshot;
};

/// Native C++ preservation layer replacing embedded Zee:
/// - Atomic transactional saves (temp file + flush + backup + atomic rename)
/// - Append-only WAL / local history snapshots compatible with Ned's CoW rope
class PreservationService {
  public:
    explicit PreservationService(std::filesystem::path historyRoot = {});

    void setHistoryRoot(const std::filesystem::path& historyRoot);
    const std::filesystem::path& historyRoot() const { return historyRoot_; }

    /// Writes `content` atomically to `targetPath`. When `targetPath` already exists
    /// and a history root is configured, stores a pre-edit shadow backup snapshot first.
    SaveResult atomicSave(const std::filesystem::path& targetPath,
                          const std::string& content,
                          const std::string& reason = "save");

    /// Appends a crash-recovery / checkpoint snapshot to the local history WAL.
    std::optional<SnapshotRecord> recordSnapshot(const std::filesystem::path& sourcePath,
                                                 const std::string& content,
                                                 const std::string& reason = "checkpoint");

    /// Lists recorded snapshots (optionally filtered by sourcePath).
    std::vector<SnapshotRecord> listSnapshots(const std::filesystem::path& filterPath = {}) const;

    /// Loads the stored text of a snapshot record.
    std::optional<std::string> loadSnapshotContent(const SnapshotRecord& record) const;

    /// Restores a snapshot atomically back to `targetPath` (or `record.sourcePath`).
    SaveResult restoreSnapshot(const SnapshotRecord& record,
                               const std::filesystem::path& targetOverride = {});

    /// Keeps at most `maxPerFile` most recent snapshots per source file.
    std::size_t prune(std::size_t maxPerFile = 50);

  private:
    std::filesystem::path indexPath() const;
    std::filesystem::path blobsDir() const;
    std::uint64_t nextSequenceId() const;

    std::filesystem::path historyRoot_;
};

} // namespace zd::preservation
