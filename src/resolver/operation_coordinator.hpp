// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace zd::resolver {

enum class LeaseMode {
    SharedRead,
    ExclusiveWrite,
    ExclusiveLifecycle,
    TransactionalInstall
};

struct LeaseToken {
    std::uint64_t leaseId = 0;
    std::uint64_t generation = 0;
    std::string resource;
    std::string owner;
    LeaseMode mode = LeaseMode::SharedRead;
    std::shared_ptr<std::atomic<bool>> cancelled;

    bool valid() const { return leaseId != 0; }
};

/// Prevents race conditions across concurrent extension installs, updates,
/// toolchain scans, and project configures via bounded, non-blocking leases.
class OperationCoordinator {
  public:
    LeaseToken tryAcquire(const std::string& resource,
                          const std::string& owner,
                          LeaseMode mode,
                          std::chrono::milliseconds ttl = std::chrono::seconds(30));

    bool release(const LeaseToken& token);
    bool cancelOwner(const std::string& owner);
    std::size_t activeLeaseCount() const;
    std::vector<LeaseToken> activeLeases() const;

  private:
    struct Entry {
        LeaseToken token;
        std::chrono::steady_clock::time_point expiresAt;
    };

    void pruneExpiredLocked(std::chrono::steady_clock::time_point now) const;
    static bool isExclusive(LeaseMode m) { return m != LeaseMode::SharedRead; }

    mutable std::mutex mutex_;
    std::uint64_t nextId_ = 1;
    std::uint64_t generation_ = 1;
    mutable std::unordered_map<std::string, std::vector<Entry>> leases_;
};

} // namespace zd::resolver
