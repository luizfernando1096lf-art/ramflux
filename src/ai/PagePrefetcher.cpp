// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "PagePrefetcher.h"
#include "IoCostTracker.h"
#include "StandbyScanner.h"
#include "ntapi/FluxNTAPI.h"
#include "core/Logger.h"
#include <windows.h>
#include <psapi.h>
#include <algorithm>
#include <cmath>
namespace RAMFlux::AI {
using Core::Logger;
PagePrefetcher::PagePrefetcher() {
    m_lastPrefetch = std::chrono::steady_clock::now();
    m_lastCollect = std::chrono::steady_clock::now();
}
void PagePrefetcher::refresh() {
    if(!m_enabled) return;
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
        now - m_lastCollect).count();
    if(elapsed < PAGE_COLLECT_INTERVAL_SEC) return;
    m_lastCollect = now;
    std::lock_guard<std::mutex> lock(m_mtx);
    for(auto it = m_pageCache.begin(); it != m_pageCache.end(); ) {
        auto age = std::chrono::duration_cast<std::chrono::seconds>(
            now - it->second.collectedAt).count();
        if(age > PAGE_COLLECT_INTERVAL_SEC * 2)
            it = m_pageCache.erase(it);
        else
            ++it;
    }
}
bool PagePrefetcher::collectForPid(uint32_t pid, std::vector<uint64_t>& out) {
    out.clear();
    out.reserve(MAX_PAGES_PER_PROCESS);
    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION |
        PROCESS_VM_READ, FALSE, pid);
    if(!hProcess) {
        NtApi::ScopedPrivilege _priv(SE_DEBUG_NAME);
        hProcess = OpenProcess(PROCESS_QUERY_INFORMATION |
            PROCESS_VM_READ, FALSE, pid);
    }
    if(!hProcess) return false;
    uint8_t* addr = nullptr;
    MEMORY_BASIC_INFORMATION mbi;
    int regionCount = 0;
    while(regionCount < static_cast<int>(MAX_REGIONS_PER_PROCESS) &&
        out.size() < MAX_PAGES_PER_PROCESS &&
        VirtualQueryEx(hProcess, addr, &mbi, sizeof(mbi)) == sizeof(mbi)) {
        regionCount++;
        if(mbi.State == MEM_COMMIT &&
            (mbi.Type == MEM_PRIVATE || mbi.Type == MEM_MAPPED) &&
            (mbi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE |
                PAGE_READONLY | PAGE_WRITECOPY))) {
            uint64_t regionStart = reinterpret_cast<uint64_t>(mbi.BaseAddress);
            uint64_t regionSize = mbi.RegionSize;
            size_t pagesInRegion = regionSize / 4096;
            size_t remaining = MAX_PAGES_PER_PROCESS - out.size();
            size_t desired = std::min(remaining, std::max(size_t{1}, pagesInRegion / 4));
            if(desired == 0) desired = 1;
            size_t step = pagesInRegion / desired;
            if(step < 1) step = 1;
            for(size_t i = 0; i < pagesInRegion && out.size() < MAX_PAGES_PER_PROCESS; i += step) {
                out.push_back(regionStart + i * 4096);
            }
        }
        addr = reinterpret_cast<uint8_t*>(mbi.BaseAddress) + mbi.RegionSize;
    }
    CloseHandle(hProcess);
    return !out.empty();
}
void PagePrefetcher::collectPages(uint32_t pid, const std::wstring&) {
    std::vector<uint64_t> addresses;
    if(!collectForPid(pid, addresses)) return;
    std::lock_guard<std::mutex> lock(m_mtx);
    PageCache cache;
    cache.addresses = std::move(addresses);
    cache.collectedAt = std::chrono::steady_clock::now();
    m_pageCache[pid] = std::move(cache);
}
std::vector<uint32_t> PagePrefetcher::selectCandidates(
    const std::vector<ProcessIoCost>& topIoCost,
    const std::vector<ProcessStandbyEntry>& topStandby) const
{
    struct ScoredPid { uint32_t pid; double score; };
    std::unordered_map<uint32_t, double> pidScores;
    for(const auto& c : topIoCost)
        pidScores[c.pid] += c.costScore;
    for(const auto& s : topStandby)
        pidScores[s.pid] += static_cast<double>(s.standbyBytes) / (1024.0 * 1024 * 1024) * 10.0;
    std::vector<ScoredPid> sorted;
    sorted.reserve(pidScores.size());
    for(const auto& [pid, score] : pidScores)
        sorted.push_back({pid, score});
    std::sort(sorted.begin(), sorted.end(),
        [](const ScoredPid& a, const ScoredPid& b) { return a.score > b.score; });
    std::vector<uint32_t> result;
    size_t k = std::min(MAX_PREFETCH_PROCESSES, sorted.size());
    for(size_t i = 0; i < k; ++i)
        result.push_back(sorted[i].pid);
    return result;
}
PrefetchReport PagePrefetcher::tryPrefetch(double mlScore, bool stormWarning,
    const std::vector<ProcessIoCost>& topIoCost,
    const std::vector<ProcessStandbyEntry>& topStandby)
{
    PrefetchReport r;
    if(!m_enabled.load()) return r;
    bool shouldPrefetch = stormWarning || (mlScore >= MIN_ML_SCORE_FOR_PREFETCH);
    if(!shouldPrefetch) return r;
    auto now = std::chrono::steady_clock::now();
    auto candidates = selectCandidates(topIoCost, topStandby);
    if(candidates.empty()) return r;
    {
        std::lock_guard<std::mutex> lock(m_mtx);
        auto cooldownElapsed = std::chrono::duration_cast<std::chrono::seconds>(
            now - m_lastPrefetch).count();
        if(cooldownElapsed < PREFETCH_COOLDOWN_SEC) {
            r.rateLimited = true;
            r.reason = "rate_limited";
            return r;
        }
    }
    uint64_t totalPages = 0;
    int targeted = 0;
    for(uint32_t pid : candidates) {
        bool hasCache = false;
        {
            std::lock_guard<std::mutex> lock(m_mtx);
            auto it = m_pageCache.find(pid);
            hasCache = (it != m_pageCache.end() && !it->second.addresses.empty());
        }
        if(!hasCache)
            collectPages(pid, L"");
        std::vector<uint64_t> addresses;
        {
            std::lock_guard<std::mutex> lock(m_mtx);
            auto it = m_pageCache.find(pid);
            if(it == m_pageCache.end() || it->second.addresses.empty()) continue;
            addresses = it->second.addresses;
        }
        size_t batchSize = std::min(addresses.size(), MAX_PAGES_PER_PROCESS);
        addresses.resize(batchSize);
        if(NtApi::prefetchProcessPages(pid, addresses.data(), addresses.size())) {
            totalPages += batchSize;
            targeted++;
        }
    }
    if(totalPages == 0) return r;
    {
        std::lock_guard<std::mutex> lock(m_mtx);
        m_lastPrefetch = now;
    }
    m_totalPrefetches++;
    m_totalPagesPrefetched += totalPages;
    r.triggered = true;
    r.processesTargeted = targeted;
    r.pagesPrefetched = totalPages;
    r.bytesPrefetched = totalPages * 4096;
    r.totalPrefetches = m_totalPrefetches;
    r.totalPagesEver = m_totalPagesPrefetched;
    if(stormWarning) r.reason = "storm_warning";
    else if(mlScore >= MIN_ML_SCORE_FOR_PREFETCH)
        r.reason = "ml_score_" + std::to_string(static_cast<int>(mlScore));
    Logger::instance().info(std::string("[PagePrefetcher] Prefetch ")
        + std::to_string(targeted) + " processes, "
        + std::to_string(totalPages) + " pages ("
        + std::to_string(totalPages * 4) + "KB) — reason: " + r.reason);
    return r;
}
void PagePrefetcher::reset() {
    std::lock_guard<std::mutex> lock(m_mtx);
    m_pageCache.clear();
    m_stats.clear();
    m_totalPrefetches = 0;
    m_totalPagesPrefetched = 0;
}
void PagePrefetcher::setEnabled(bool enabled) { m_enabled = enabled; }
bool PagePrefetcher::isEnabled() const { return m_enabled.load(); }
} // namespace RAMFlux::AI
