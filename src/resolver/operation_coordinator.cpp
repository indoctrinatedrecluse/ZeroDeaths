// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "resolver/operation_coordinator.hpp"

#include <algorithm>

namespace zd::resolver {

void OperationCoordinator::pruneExpiredLocked(std::chrono::steady_clock::time_point now) const {
    for (auto it = leases_.begin(); it != leases_.end();) {
        auto& list = it->second;
        list.erase(std::remove_if(list.begin(), list.end(),
                                  [now](const Entry& e) {
                                      return now >= e.expiresAt ||
                                             (e.token.cancelled && e.token.cancelled->load());
                                  }),
                   list.end());
        if (list.empty()) it = leases_.erase(it);
        else ++it;
    }
}

LeaseToken OperationCoordinator::tryAcquire(const std::string& resource,
                                            const std::string& owner,
                                            LeaseMode mode,
                                            std::chrono::milliseconds ttl) {
    if (resource.empty() || owner.empty() || ttl.count() <= 0) {
        return {};
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto now = std::chrono::steady_clock::now();
    pruneExpiredLocked(now);

    auto& list = leases_[resource];
    if (isExclusive(mode)) {
        if (!list.empty()) {
            return {}; // blocked by existing reader or exclusive owner
        }
    } else {
        for (const auto& e : list) {
            if (isExclusive(e.token.mode)) {
                return {}; // blocked by exclusive writer/installer
            }
        }
    }

    LeaseToken tok;
    tok.leaseId = nextId_++;
    tok.generation = generation_++;
    tok.resource = resource;
    tok.owner = owner;
    tok.mode = mode;
    tok.cancelled = std::make_shared<std::atomic<bool>>(false);

    list.push_back({tok, now + ttl});
    return tok;
}

bool OperationCoordinator::release(const LeaseToken& token) {
    if (!token.valid()) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = leases_.find(token.resource);
    if (it == leases_.end()) return false;
    auto& list = it->second;
    const auto oldSize = list.size();
    list.erase(std::remove_if(list.begin(), list.end(),
                              [&](const Entry& e) { return e.token.leaseId == token.leaseId; }),
               list.end());
    if (list.empty()) leases_.erase(it);
    return list.size() != oldSize;
}

bool OperationCoordinator::cancelOwner(const std::string& owner) {
    if (owner.empty()) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    bool any = false;
    for (auto& [res, list] : leases_) {
        for (auto& e : list) {
            if (e.token.owner == owner && e.token.cancelled) {
                e.token.cancelled->store(true);
                any = true;
            }
        }
    }
    pruneExpiredLocked(std::chrono::steady_clock::now());
    return any;
}

std::size_t OperationCoordinator::activeLeaseCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto now = std::chrono::steady_clock::now();
    pruneExpiredLocked(now);
    std::size_t count = 0;
    for (const auto& [res, list] : leases_) {
        (void)res;
        count += list.size();
    }
    return count;
}

std::vector<LeaseToken> OperationCoordinator::activeLeases() const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto now = std::chrono::steady_clock::now();
    pruneExpiredLocked(now);
    std::vector<LeaseToken> out;
    for (const auto& [res, list] : leases_) {
        (void)res;
        for (const auto& e : list) {
            out.push_back(e.token);
        }
    }
    return out;
}

} // namespace zd::resolver
