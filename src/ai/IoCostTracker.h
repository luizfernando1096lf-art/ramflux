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
struct ProcessIoCost {
    uint32_t pid{0};
    std::wstring name;
    double costScore{0.0};
    uint64_t lastFaultDelta{0};
    int sampleCount{0};
};
struct IoCostReport {
    std::vector<ProcessIoCost> topCostProcesses;
    double systemIoCost{0.0};
    int trackedProcesses{0};
    int totalSamples{0};
    std::chrono::steady_clock::time_point lastCleanTime;
    bool cleanInProgress{false};
};
class IoCostTracker {
public:
    IoCostTracker();
    void beforeClean();
    void afterClean();
    void evaluateCosts();
    double costScore(uint32_t pid) const;
    std::vector<ProcessIoCost> topCostProcesses(size_t n = 10) const;
    IoCostReport report() const;
    void reset();
    void setEnabled(bool enabled);
    bool isEnabled() const;
    void setAlpha(double alpha);
    static constexpr double DEFAULT_ALPHA{0.3};
    static constexpr int EVALUATION_DELAY_SEC{30};
    static constexpr double MAX_COST_SCORE{100.0};
private:
    using FaultSnapshot = std::unordered_map<uint32_t, uint64_t>;
    FaultSnapshot takeSnapshot() const;
    void topCostProcessesUnlocked(std::vector<ProcessIoCost>& out, size_t n = 10) const;
    std::unordered_map<uint32_t, ProcessIoCost> m_costs;
    FaultSnapshot m_beforeSnapshot;
    std::chrono::steady_clock::time_point m_lastCleanStart;
    std::chrono::steady_clock::time_point m_lastCleanEnd;
    mutable std::mutex m_mtx;
    std::atomic<bool> m_enabled{true};
    std::atomic<bool> m_cleanInProgress{false};
    std::atomic<double> m_alpha{DEFAULT_ALPHA};
    std::atomic<int> m_totalSamples{0};
};
} // namespace RAMFlux::AI
