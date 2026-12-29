// SPDX-License-Identifier: MIT
// Copyright (C) 2025 RAMFlux Technologies
#pragma once
#include <atomic>
#include <chrono>
#include <mutex>
#include <unordered_map>
#include <cstdint>
#include <windows.h>
namespace RAMFlux::Scheduler {
class CpuLimiter {
public:
    CpuLimiter();
    ~CpuLimiter();
    void setEnabled(bool enabled);
    bool isEnabled() const;
    void setLimitPercent(uint32_t percent);
    uint32_t limitPercent() const;
    void setProcessThresholdMB(uint64_t mb);
    uint64_t processThresholdMB() const;
    void setSystemCpuThreshold(double percent);
    double systemCpuThreshold() const;
    void update();
    void reset();
    int limitedProcessCount() const;
    std::vector<uint32_t> limitedPids() const;
private:
    bool shouldLimit(const std::wstring& name, uint64_t workingSetBytes, uint32_t pid) const;
    void applyLimit(uint32_t pid);
    void removeLimit(uint32_t pid);
    void cleanupZombies();
    std::atomic<bool> m_enabled{false};
    std::atomic<uint32_t> m_limitPercent{50};
    std::atomic<uint64_t> m_processThresholdMB{512};
    std::atomic<double> m_systemCpuThreshold{70.0};
    mutable std::mutex m_mutex;
    std::unordered_map<uint32_t, HANDLE> m_jobHandles;
    std::chrono::steady_clock::time_point m_lastUpdate;
    uint32_t m_selfPid{0};
    uint64_t m_prevTotal{0}, m_prevIdle{0};
    std::atomic<bool> m_resetCpuStats{true};
    static constexpr int UPDATE_INTERVAL_MS = 10000;
};
} // namespace RAMFlux::Scheduler