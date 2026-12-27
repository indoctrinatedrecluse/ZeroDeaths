// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "preservation/preservation_service.hpp"

#include "json.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <unordered_map>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace zd::preservation {

namespace {

using json = nlohmann::json;

std::int64_t nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

std::uint64_t fnv1a64(const std::string& s) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (unsigned char c : s) {
        hash ^= c;
        hash *= 1099511628211ULL;
    }
    return hash;
}

bool writeAllAndSync(const std::filesystem::path& path, const std::string& data, std::string& errorOut) {
#ifdef _WIN32
    FILE* fp = _wfopen(path.c_str(), L"wb");
#else
    FILE* fp = std::fopen(path.c_str(), "wb");
#endif
    if (!fp) {
        errorOut = "Failed to open file for write: " + path.string();
        return false;
    }

    const std::size_t written = data.empty() ? 0 : std::fwrite(data.data(), 1, data.size(), fp);
    if (written != data.size()) {
        std::fclose(fp);
        errorOut = "Short write to file: " + path.string();
        return false;
    }

    if (std::fflush(fp) != 0) {
        std::fclose(fp);
        errorOut = "Flush failed for file: " + path.string();
        return false;
    }

#ifdef _WIN32
    _commit(_fileno(fp));
#else
    ::fsync(::fileno(fp));
#endif
    std::fclose(fp);
    return true;
}

std::optional<std::string> readAll(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

bool atomicReplace(const std::filesystem::path& tempPath,
                   const std::filesystem::path& targetPath,
                   std::string& errorOut) {
#ifdef _WIN32
    if (!MoveFileExW(tempPath.c_str(),
                     targetPath.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const DWORD err = GetLastError();
        errorOut = "MoveFileExW failed with error " + std::to_string(err);
        return false;
    }
    return true;
#else
    std::error_code ec;
    std::filesystem::rename(tempPath, targetPath, ec);
    if (ec) {
        errorOut = "rename failed: " + ec.message();
        return false;
    }
    return true;
#endif
}

std::string normalizePathString(const std::filesystem::path& p) {
    std::error_code ec;
    auto c = std::filesystem::weakly_canonical(p, ec);
    return (ec ? p.lexically_normal() : c).generic_string();
}

std::filesystem::path uniqueTempPathFor(const std::filesystem::path& target) {
    static std::atomic<std::uint64_t> counter{0};
    const auto n = counter.fetch_add(1, std::memory_order_relaxed);
    std::ostringstream oss;
    oss << target.filename().string() << ".zd-tmp." << n;
    return target.parent_path() / oss.str();
}

} // namespace

PreservationService::PreservationService(std::filesystem::path historyRoot)
    : historyRoot_(std::move(historyRoot)) {}

void PreservationService::setHistoryRoot(const std::filesystem::path& historyRoot) {
    historyRoot_ = historyRoot;
}

std::filesystem::path PreservationService::indexPath() const {
    return historyRoot_ / "wal_index.jsonl";
}

std::filesystem::path PreservationService::blobsDir() const {
    return historyRoot_ / "blobs";
}

std::uint64_t PreservationService::nextSequenceId() const {
    auto existing = listSnapshots();
    std::uint64_t maxId = 0;
    for (const auto& r : existing) {
        maxId = std::max(maxId, r.id);
    }
    return maxId + 1;
}

std::optional<SnapshotRecord> PreservationService::recordSnapshot(const std::filesystem::path& sourcePath,
                                                                  const std::string& content,
                                                                  const std::string& reason) {
    if (historyRoot_.empty()) {
        return std::nullopt;
    }

    std::error_code ec;
    std::filesystem::create_directories(blobsDir(), ec);
    if (ec) {
        return std::nullopt;
    }

    SnapshotRecord rec;
    rec.id = nextSequenceId();
    rec.unixTimestampMs = nowMs();
    rec.sourcePath = normalizePathString(sourcePath);
    rec.reason = reason;
    rec.sizeBytes = static_cast<std::uint64_t>(content.size());

    std::ostringstream blobName;
    blobName << rec.id << "_" << std::hex << fnv1a64(content) << ".snap";
    rec.blobFile = blobName.str();

    std::string writeErr;
    const auto blobPath = blobsDir() / rec.blobFile;
    if (!writeAllAndSync(blobPath, content, writeErr)) {
        return std::nullopt;
    }

    json j = {
        {"id", rec.id},
        {"ts", rec.unixTimestampMs},
        {"path", rec.sourcePath},
        {"reason", rec.reason},
        {"blob", rec.blobFile},
        {"size", rec.sizeBytes},
    };

    std::ofstream out(indexPath(), std::ios::binary | std::ios::app);
    if (!out) {
        return std::nullopt;
    }
    out << j.dump() << "\n";
    out.flush();
    return rec;
}

SaveResult PreservationService::atomicSave(const std::filesystem::path& targetPath,
                                           const std::string& content,
                                           const std::string& reason) {
    SaveResult result;
    std::error_code ec;

    if (targetPath.has_parent_path()) {
        std::filesystem::create_directories(targetPath.parent_path(), ec);
        if (ec) {
            result.error = "Failed to create parent directories: " + ec.message();
            return result;
        }
    }

    // Shadow backup existing file content before mutating on disk
    if (!historyRoot_.empty() && std::filesystem::exists(targetPath, ec)) {
        if (auto prev = readAll(targetPath)) {
            result.backupSnapshot = recordSnapshot(targetPath, *prev, "pre-" + reason);
        }
    }

    const auto tempPath = uniqueTempPathFor(targetPath);
    if (!writeAllAndSync(tempPath, content, result.error)) {
        std::filesystem::remove(tempPath, ec);
        return result;
    }

    if (!atomicReplace(tempPath, targetPath, result.error)) {
        std::filesystem::remove(tempPath, ec);
        return result;
    }

    // Record the newly saved state in the WAL as well
    if (!historyRoot_.empty()) {
        recordSnapshot(targetPath, content, reason);
    }

    result.ok = true;
    return result;
}

std::vector<SnapshotRecord> PreservationService::listSnapshots(const std::filesystem::path& filterPath) const {
    std::vector<SnapshotRecord> out;
    if (historyRoot_.empty()) {
        return out;
    }

    std::ifstream in(indexPath(), std::ios::binary);
    if (!in) {
        return out;
    }

    const std::string filterNorm = filterPath.empty() ? std::string{} : normalizePathString(filterPath);
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty()) {
            continue;
        }
        try {
            json j = json::parse(line);
            SnapshotRecord rec;
            rec.id = j.value("id", static_cast<std::uint64_t>(0));
            rec.unixTimestampMs = j.value("ts", static_cast<std::int64_t>(0));
            rec.sourcePath = j.value("path", std::string{});
            rec.reason = j.value("reason", std::string{});
            rec.blobFile = j.value("blob", std::string{});
            rec.sizeBytes = j.value("size", static_cast<std::uint64_t>(0));
            if (filterNorm.empty() || rec.sourcePath == filterNorm) {
                out.push_back(std::move(rec));
            }
        } catch (...) {
            // Skip corrupted WAL tail line safely
        }
    }
    return out;
}

std::optional<std::string> PreservationService::loadSnapshotContent(const SnapshotRecord& record) const {
    if (historyRoot_.empty() || record.blobFile.empty()) {
        return std::nullopt;
    }
    return readAll(blobsDir() / record.blobFile);
}

SaveResult PreservationService::restoreSnapshot(const SnapshotRecord& record,
                                                const std::filesystem::path& targetOverride) {
    SaveResult res;
    auto content = loadSnapshotContent(record);
    if (!content) {
        res.error = "Snapshot blob missing: " + record.blobFile;
        return res;
    }
    const std::filesystem::path target =
        targetOverride.empty() ? std::filesystem::path(record.sourcePath) : targetOverride;
    return atomicSave(target, *content, "restore");
}

std::size_t PreservationService::prune(std::size_t maxPerFile) {
    if (historyRoot_.empty()) {
        return 0;
    }

    auto all = listSnapshots();
    std::unordered_map<std::string, std::vector<SnapshotRecord>> byFile;
    for (const auto& rec : all) {
        byFile[rec.sourcePath].push_back(rec);
    }

    std::vector<SnapshotRecord> keep;
    std::vector<std::filesystem::path> dropBlobs;
    std::size_t removed = 0;
    std::error_code ec;

    for (auto& [path, list] : byFile) {
        std::sort(list.begin(), list.end(), [](const SnapshotRecord& a, const SnapshotRecord& b) {
            return a.id < b.id;
        });
        const std::size_t dropCount = list.size() > maxPerFile ? list.size() - maxPerFile : 0;
        for (std::size_t i = 0; i < dropCount; ++i) {
            dropBlobs.push_back(blobsDir() / list[i].blobFile);
        }
        for (std::size_t i = dropCount; i < list.size(); ++i) {
            keep.push_back(list[i]);
        }
    }

    if (dropBlobs.empty()) {
        return 0;
    }

    std::sort(keep.begin(), keep.end(), [](const SnapshotRecord& a, const SnapshotRecord& b) {
        return a.id < b.id;
    });

    std::ostringstream idx;
    for (const auto& rec : keep) {
        json j = {
            {"id", rec.id},
            {"ts", rec.unixTimestampMs},
            {"path", rec.sourcePath},
            {"reason", rec.reason},
            {"blob", rec.blobFile},
            {"size", rec.sizeBytes},
        };
        idx << j.dump() << "\n";
    }

    // Rewrite the index before deleting blobs so a crash cannot leave dangling references.
    std::string err;
    const auto tmpIdx = uniqueTempPathFor(indexPath());
    if (!writeAllAndSync(tmpIdx, idx.str(), err)) {
        std::filesystem::remove(tmpIdx, ec);
        return 0;
    }
    if (!atomicReplace(tmpIdx, indexPath(), err)) {
        std::filesystem::remove(tmpIdx, ec);
        return 0;
    }
    for (const auto& blob : dropBlobs) {
        if (std::filesystem::remove(blob, ec)) ++removed;
    }
    return removed;
}

} // namespace zd::preservation
