// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "IoCostTracker.h"
#include "process/ProcessCache.h"
#include <algorithm>
namespace RAMFlux::AI {
IoCostTracker::IoCostTracker() {
    m_lastCleanStart = std::chrono::steady_clock::now();
    m_lastCleanEnd = std::chrono::steady_clock::now();
}
IoCostTracker::FaultSnapshot IoCostTracker::takeSnapshot() const {
    FaultSnapshot snap;
    auto entries = Process::ProcessCache::instance().processes();
    for(const auto& e : entries)
        snap[e.pid] = e.pageFaults;
    return snap;
}
void IoCostTracker::beforeClean() {
    if(!m_enabled) return;
    std::lock_guard<std::mutex> lock(m_mtx);
    m_beforeSnapshot = takeSnapshot();
    m_lastCleanStart = std::chrono::steady_clock::now();
    m_cleanInProgress = true;
}
void IoCostTracker::afterClean() {
    if(!m_enabled) return;
    std::lock_guard<std::mutex> lock(m_mtx);
    m_lastCleanEnd = std::chrono::steady_clock::now();
}
void IoCostTracker::evaluateCosts() {
    if(!m_enabled) return;
    FaultSnapshot before;
    {
        std::lock_guard<std::mutex> lock(m_mtx);
        if(m_beforeSnapshot.empty()) return;
        auto elapsed = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - m_lastCleanStart).count();
        if(elapsed < EVALUATION_DELAY_SEC) return;
        before = std::move(m_beforeSnapshot);
        m_beforeSnapshot.clear();
        m_cleanInProgress = false;
    }
    auto current = takeSnapshot();
    std::lock_guard<std::mutex> lock(m_mtx);
    for(auto& [pid, beforeFaults] : before) {
        auto it = current.find(pid);
        if(it == current.end()) continue;
        uint64_t delta = (it->second > beforeFaults) ? (it->second - beforeFaults) : 0;
        auto& entry = m_costs[pid];
        entry.pid = pid;
        auto entries = Process::ProcessCache::instance().processes();
        for(const auto& e : entries) {
            if(e.pid == pid) {
                entry.name = e.name;
                break;
            }
        }
        entry.lastFaultDelta = delta;
        entry.sampleCount++;
        double alpha = m_alpha.load(std::memory_order_relaxed);
        double newCost = std::min(MAX_COST_SCORE,
            static_cast<double>(delta) / 100.0);
        entry.costScore = entry.costScore * (1.0 - alpha) + newCost * alpha;
    }
    m_totalSamples.fetch_add(1, std::memory_order_relaxed);
}
double IoCostTracker::costScore(uint32_t pid) const {
    std::lock_guard<std::mutex> lock(m_mtx);
    auto it = m_costs.find(pid);
    return (it != m_costs.end()) ? it->second.costScore : 0.0;
}
std::vector<ProcessIoCost> IoCostTracker::topCostProcesses(size_t n) const {
    std::lock_guard<std::mutex> lock(m_mtx);
    std::vector<ProcessIoCost> sorted;
    sorted.reserve(m_costs.size());
    for(const auto& [pid, cost] : m_costs)
        sorted.push_back(cost);
    size_t k = std::min(n, sorted.size());
    if(k < sorted.size()) {
        std::nth_element(sorted.begin(), sorted.begin() + static_cast<ptrdiff_t>(k),
            sorted.end(), [](const ProcessIoCost& a, const ProcessIoCost& b) {
                return a.costScore > b.costScore;
            });
        sorted.resize(k);
    }
    std::sort(sorted.begin(), sorted.end(),
        [](const ProcessIoCost& a, const ProcessIoCost& b) {
            return a.costScore > b.costScore;
        });
    return sorted;
}
void IoCostTracker::topCostProcessesUnlocked(std::vector<ProcessIoCost>& out, size_t n) const {
    out.clear();
    out.reserve(m_costs.size());
    for(const auto& [pid, cost] : m_costs)
        out.push_back(cost);
    size_t k = std::min(n, out.size());
    if(k < out.size()) {
        std::nth_element(out.begin(), out.begin() + static_cast<ptrdiff_t>(k),
            out.end(), [](const ProcessIoCost& a, const ProcessIoCost& b) {
                return a.costScore > b.costScore;
            });
        out.resize(k);
    }
    std::sort(out.begin(), out.end(),
        [](const ProcessIoCost& a, const ProcessIoCost& b) {
            return a.costScore > b.costScore;
        });
}
IoCostReport IoCostTracker::report() const {
    std::lock_guard<std::mutex> lock(m_mtx);
    IoCostReport r;
    topCostProcessesUnlocked(r.topCostProcesses);
    r.trackedProcesses = static_cast<int>(m_costs.size());
    r.totalSamples = m_totalSamples.load(std::memory_order_relaxed);
    r.lastCleanTime = m_lastCleanEnd;
    r.cleanInProgress = m_cleanInProgress.load();
    double sumCost = 0.0;
    int count = 0;
    for(const auto& [pid, cost] : m_costs) {
        sumCost += cost.costScore;
        count++;
    }
    r.systemIoCost = (count > 0) ? (sumCost / count) : 0.0;
    return r;
}
void IoCostTracker::reset() {
    std::lock_guard<std::mutex> lock(m_mtx);
    m_costs.clear();
    m_beforeSnapshot.clear();
    m_totalSamples.store(0, std::memory_order_relaxed);
    m_cleanInProgress.store(false);
}
void IoCostTracker::setEnabled(bool enabled) { m_enabled.store(enabled); }
bool IoCostTracker::isEnabled() const { return m_enabled.load(); }
void IoCostTracker::setAlpha(double alpha) { m_alpha.store(std::clamp(alpha, 0.01, 1.0)); }
} // namespace RAMFlux::AI
