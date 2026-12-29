// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <windows.h>
namespace RAMFlux::Scheduler {
class IoBandwidthThrottler {
public:
    IoBandwidthThrottler();
    ~IoBandwidthThrottler();
    void setEnabled(bool enabled);
    bool isEnabled() const;
    void setDiskQueueThreshold(double threshold);
    double diskQueueThreshold() const;
    void setIoPriorityLevel(int level);
    int ioPriorityLevel() const;
    void update();
    void reset();
    int throttledProcessCount() const;
    static constexpr double DEFAULT_DISK_QUEUE_THRESHOLD = 2.0;
    static constexpr int DEFAULT_IO_PRIORITY = 0;
private:
    bool shouldThrottle(const std::wstring& name, uint64_t workingSetBytes, uint32_t pid) const;
    void applyThrottle(uint32_t pid, int originalPriority);
    void removeThrottle(uint32_t pid);
    std::atomic<bool> m_enabled{false};
    std::atomic<double> m_diskQueueThreshold{DEFAULT_DISK_QUEUE_THRESHOLD};
    std::atomic<int> m_ioPriority{DEFAULT_IO_PRIORITY};
    mutable std::mutex m_mutex;
    mutable std::mutex m_updateMutex;
    std::unordered_map<uint32_t, int> m_throttled;
    std::chrono::steady_clock::time_point m_lastUpdate;
    uint32_t m_selfPid{0};
    bool m_wasUnderPressure{false};
    std::chrono::steady_clock::time_point m_pressureDropped;
    static constexpr int UPDATE_INTERVAL_MS = 5000;
    static constexpr int COOLDOWN_MS = 30000;
};
} // namespace RAMFlux::Scheduler
