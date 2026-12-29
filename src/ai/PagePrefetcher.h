// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
namespace RAMFlux::AI {
struct PrefetchReport {
    bool triggered{false};
    int processesTargeted{0};
    uint64_t pagesPrefetched{0};
    uint64_t bytesPrefetched{0};
    std::string reason;
    int totalPrefetches{0};
    uint64_t totalPagesEver{0};
    bool rateLimited{false};
};
struct ProcessStandbyEntry;
struct ProcessIoCost;
class PagePrefetcher {
public:
    PagePrefetcher();
    void refresh();
    PrefetchReport tryPrefetch(double mlScore, bool stormWarning,
        const std::vector<ProcessIoCost>& topIoCost,
        const std::vector<ProcessStandbyEntry>& topStandby);
    void reset();
    void setEnabled(bool enabled);
    bool isEnabled() const;
    static constexpr size_t MAX_PAGES_PER_PROCESS{1024};
    static constexpr int PREFETCH_COOLDOWN_SEC{60};
    static constexpr size_t MAX_PREFETCH_PROCESSES{3};
    static constexpr size_t MAX_REGIONS_PER_PROCESS{512};
    static constexpr double MIN_ML_SCORE_FOR_PREFETCH{50.0};
    static constexpr int PAGE_COLLECT_INTERVAL_SEC{120};
private:
    struct PageCache {
        std::vector<uint64_t> addresses;
        std::chrono::steady_clock::time_point collectedAt;
    };
    struct PrefetchStats {
        int64_t hardFaultsBefore{0};
        std::chrono::steady_clock::time_point time;
    };
    void collectPages(uint32_t pid, const std::wstring& name);
    bool collectForPid(uint32_t pid, std::vector<uint64_t>& out);
    std::vector<uint32_t> selectCandidates(
        const std::vector<ProcessIoCost>& topIoCost,
        const std::vector<ProcessStandbyEntry>& topStandby) const;
    std::unordered_map<uint32_t, PageCache> m_pageCache;
    std::unordered_map<uint32_t, PrefetchStats> m_stats;
    std::chrono::steady_clock::time_point m_lastPrefetch;
    mutable std::mutex m_mtx;
    std::atomic<bool> m_enabled{true};
    std::chrono::steady_clock::time_point m_lastCollect;
    std::atomic<int> m_totalPrefetches{0};
    std::atomic<uint64_t> m_totalPagesPrefetched{0};
};
} // namespace RAMFlux::AI
