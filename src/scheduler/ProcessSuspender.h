// SPDX-License-Identifier: MIT
// Copyright (C) 2025 RAMFlux Technologies
#pragma once
#include <atomic>
#include <chrono>
#include <mutex>
#include <unordered_map>
#include <cstdint>
#include <string>
#include <windows.h>
namespace RAMFlux::Scheduler {
class ProcessSuspender {
public:
    ProcessSuspender();
    ~ProcessSuspender();
    void setEnabled(bool enabled);
    bool isEnabled() const;
    void setSuspendThresholdMB(uint64_t mb);
    uint64_t suspendThresholdMB() const;
    void setMinIdleSeconds(int seconds);
    int minIdleSeconds() const;
    void setMaxSuspendedCount(int count);
    int maxSuspendedCount() const;
    void addExemptPid(uint32_t pid);
    void clearExemptPids();
    void update(double pressureScore, uint64_t freeRamMB);
    void reset();
    int suspendedCount() const;
    std::vector<uint32_t> suspendedPids() const;
    uint64_t totalSuspended() const { return m_totalSuspended.load(); }
private:
    bool shouldSuspend(uint32_t pid, const std::wstring& name, uint64_t wsBytes, uint64_t idleSeconds) const;
    void cleanupZombies();
    std::atomic<bool> m_enabled{false};
    std::atomic<uint64_t> m_suspendThresholdMB{1024};
    std::atomic<int> m_minIdleSeconds{120};
    std::atomic<int> m_maxSuspendedCount{20};
    std::atomic<uint64_t> m_totalSuspended{0};
    mutable std::mutex m_mutex;
    std::unordered_map<uint32_t, std::pair<std::chrono::steady_clock::time_point, std::wstring>> m_suspended;
    std::chrono::steady_clock::time_point m_lastUpdate;
    uint32_t m_selfPid{0};
    bool m_wasUnderPressure{false};
    std::vector<uint32_t> m_exemptPids;
    static constexpr int UPDATE_INTERVAL_MS = 15000;
    static constexpr int MIN_SUSPEND_DURATION_MS = 60000;
};
} // namespace RAMFlux::Scheduler