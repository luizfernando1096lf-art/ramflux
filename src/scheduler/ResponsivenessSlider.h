// SPDX-License-Identifier: MIT
// Copyright (C) 2025 RAMFlux Technologies
#pragma once
#include <atomic>
#include <cstdint>
#include <string_view>
#include <mutex>
namespace RAMFlux::Scheduler {
class ResponsivenessSlider {
public:
    ResponsivenessSlider();
    void setLevel(int level);    // 0 (Max Performance) to 10 (Max Responsiveness)
    int level() const;
    float normalized() const;     // 0.0 to 1.0
    std::string_view label() const;
    bool backgroundCpuLimitingEnabled() const;
    int cpuHardCapPercent() const;          // 0 = disabled
    bool processSuspensionEnabled() const;
    uint64_t suspendThresholdMB() const;
    uint64_t suspendInactivitySeconds() const;
    bool networkQoSEnabled() const;
    int netLowPriorityThreshold() const;    // connection count threshold
    bool powerPlanAutomationEnabled() const;
    int powerPlanMode() const;              // 0=Perf, 1=Balanced, 2=PowerSave
private:
    std::atomic<int> m_level{5};
};
} // namespace RAMFlux::Scheduler