// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "StandbyScanner.h"
#include "ntapi/FluxNTAPI.h"
#include "process/ProcessCache.h"
#include <algorithm>
#include <cmath>
namespace RAMFlux::AI {
StandbyScanner::StandbyScanner() {
    m_lastRefresh = std::chrono::steady_clock::now();
}
void StandbyScanner::takeSample(WsSample& sample) const {
    sample.time = std::chrono::steady_clock::now();
    sample.standbyTotal = NtApi::getStandbyMemorySize();
    auto entries = Process::ProcessCache::instance().processes();
    sample.pageFaults.reserve(entries.size());
    sample.workingSet.reserve(entries.size());
    for(const auto& e : entries) {
        if(e.pid <= 4) continue;
        sample.pageFaults[e.pid] = e.pageFaults;
        sample.workingSet[e.pid] = e.workingSet;
    }
}
void StandbyScanner::distributeClean(const WsSample& before, const WsSample& after) {
    uint64_t freedBytes = (before.standbyTotal > after.standbyTotal)
        ? (before.standbyTotal - after.standbyTotal) : 0;
    if(freedBytes < MIN_CLEAN_DELTA) return;
    uint64_t totalWsBefore = 0;
    for(const auto& [pid, ws] : before.workingSet)
        totalWsBefore += ws;
    if(totalWsBefore == 0) return;
    struct ProcessScore { uint32_t pid; double score; };
    std::vector<ProcessScore> scores;
    scores.reserve(before.pageFaults.size());
    double totalScore = 0.0;
    for(const auto& [pid, beforeFaults] : before.pageFaults) {
        auto curIt = after.pageFaults.find(pid);
        uint64_t faultDelta = 0;
        if(curIt != after.pageFaults.end() && curIt->second > beforeFaults)
            faultDelta = curIt->second - beforeFaults;
        auto wsIt = before.workingSet.find(pid);
        uint64_t ws = (wsIt != before.workingSet.end()) ? wsIt->second : 0;
        double wsWeight = static_cast<double>(ws) / totalWsBefore;
        double score = static_cast<double>(faultDelta) * (1.0 + wsWeight);
        if(score > 0.0) {
            scores.push_back({pid, score});
            totalScore += score;
        }
    }
    constexpr double ALPHA = 0.3;
    auto getProcessName = [](uint32_t pid) -> std::wstring {
        for(const auto& e : Process::ProcessCache::instance().processes())
            if(e.pid == pid) return e.name;
        return {};
    };
    if(totalScore > 0.0) {
        for(const auto& ps : scores) {
            double inferred = static_cast<double>(freedBytes) * (ps.score / totalScore);
            auto& entry = m_entries[ps.pid];
            entry.pid = ps.pid;
            auto wsIt = before.workingSet.find(ps.pid);
            if(wsIt != before.workingSet.end()) entry.workingSet = wsIt->second;
            if(entry.name.empty()) entry.name = getProcessName(ps.pid);
            double prev = static_cast<double>(entry.standbyBytes);
            entry.standbyBytes = static_cast<uint64_t>(prev * (1.0 - ALPHA) + inferred * ALPHA);
            entry.sampleCount++;
            entry.confidence = std::min(1.0, static_cast<double>(entry.sampleCount) / 10.0);
        }
    } else {
        for(const auto& [pid, ws] : before.workingSet) {
            if(ws == 0) continue;
            double inferred = static_cast<double>(freedBytes)
                * (static_cast<double>(ws) / totalWsBefore);
            auto& entry = m_entries[pid];
            entry.pid = pid;
            entry.workingSet = ws;
            if(entry.name.empty()) entry.name = getProcessName(pid);
            double prev = static_cast<double>(entry.standbyBytes);
            entry.standbyBytes = static_cast<uint64_t>(prev * (1.0 - ALPHA) + inferred * ALPHA);
            entry.sampleCount++;
            entry.confidence = std::min(1.0, static_cast<double>(entry.sampleCount) / 10.0);
        }
    }
    m_totalSamples++;
}
void StandbyScanner::refresh() {
    if(!m_enabled) return;
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - m_lastRefresh).count();
    if(elapsed < REFRESH_INTERVAL_SEC) return;
    m_lastRefresh = now;
    WsSample current;
    takeSample(current);
    std::unordered_map<uint32_t, uint64_t> cacheCopy;
    {
        std::lock_guard<std::mutex> lock(m_mtx);
        if(m_hasPendingBefore)
            distributeClean(m_pendingBefore, current);
        m_pendingBefore = std::move(current);
        m_hasPendingBefore = true;
        cacheCopy = unlockedAllBytes();
    }
    NtApi::setProcessStandbyCache(std::move(cacheCopy));
}
std::unordered_map<uint32_t, uint64_t> StandbyScanner::unlockedAllBytes() const {
    std::unordered_map<uint32_t, uint64_t> result;
    result.reserve(m_entries.size());
    for(const auto& [pid, entry] : m_entries)
        result[pid] = entry.standbyBytes;
    return result;
}
std::unordered_map<uint32_t, uint64_t> StandbyScanner::allStandbyBytes() const {
    std::lock_guard<std::mutex> lock(m_mtx);
    return unlockedAllBytes();
}
uint64_t StandbyScanner::standbyBytes(uint32_t pid) const {
    std::lock_guard<std::mutex> lock(m_mtx);
    auto it = m_entries.find(pid);
    return (it != m_entries.end()) ? it->second.standbyBytes : 0;
}
std::vector<ProcessStandbyEntry> StandbyScanner::topStandby(size_t n) const {
    std::lock_guard<std::mutex> lock(m_mtx);
    std::vector<ProcessStandbyEntry> sorted;
    sorted.reserve(m_entries.size());
    for(const auto& [pid, entry] : m_entries)
        sorted.push_back(entry);
    size_t k = std::min(n, sorted.size());
    if(k < sorted.size()) {
        std::nth_element(sorted.begin(), sorted.begin() + static_cast<ptrdiff_t>(k),
            sorted.end(), [](const ProcessStandbyEntry& a, const ProcessStandbyEntry& b) {
                return a.standbyBytes > b.standbyBytes;
            });
        sorted.resize(k);
    }
    std::sort(sorted.begin(), sorted.end(),
        [](const ProcessStandbyEntry& a, const ProcessStandbyEntry& b) {
            return a.standbyBytes > b.standbyBytes;
        });
    return sorted;
}
StandbyReport StandbyScanner::report() const {
    std::lock_guard<std::mutex> lock(m_mtx);
    StandbyReport r;
    auto top = topStandbyUnlocked(10);
    r.topProcesses = std::move(top);
    for(const auto& e : r.topProcesses) {
        r.totalTrackedBytes += e.standbyBytes;
        r.trackedProcesses++;
    }
    r.totalSamples = m_totalSamples;
    r.hasRealData = (m_totalSamples >= 2);
    return r;
}
std::vector<ProcessStandbyEntry> StandbyScanner::topStandbyUnlocked(size_t n) const {
    std::vector<ProcessStandbyEntry> sorted;
    sorted.reserve(m_entries.size());
    for(const auto& [pid, entry] : m_entries)
        sorted.push_back(entry);
    size_t k = std::min(n, sorted.size());
    if(k < sorted.size()) {
        std::nth_element(sorted.begin(), sorted.begin() + static_cast<ptrdiff_t>(k),
            sorted.end(), [](const ProcessStandbyEntry& a, const ProcessStandbyEntry& b) {
                return a.standbyBytes > b.standbyBytes;
            });
        sorted.resize(k);
    }
    std::sort(sorted.begin(), sorted.end(),
        [](const ProcessStandbyEntry& a, const ProcessStandbyEntry& b) {
            return a.standbyBytes > b.standbyBytes;
        });
    return sorted;
}
void StandbyScanner::reset() {
    std::lock_guard<std::mutex> lock(m_mtx);
    m_entries.clear();
    m_totalSamples = 0;
    m_hasPendingBefore = false;
}
void StandbyScanner::setEnabled(bool enabled) { m_enabled = enabled; }
bool StandbyScanner::isEnabled() const { return m_enabled.load(); }
} // namespace RAMFlux::AI
