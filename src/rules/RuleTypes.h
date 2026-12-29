// SPDX-License-Identifier: MIT
// Copyright (C) 2025 RAMFlux Technologies
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <chrono>
#include "shared/Constants.h"
namespace RAMFlux::Rules {
enum class RuleType : uint8_t {
    CpuPriority = 0,
    IoPriority = 1,
    PagePriority = 2,
    CpuAffinity = 3,
    MemoryPriority = 4,
    WatchdogCpu = 5,
    WatchdogMemory = 6
};
enum class RuleAction : uint8_t {
    None = 0,
    SetCpuPriority = 1,
    SetIoPriority = 2,
    SetPagePriority = 3,
    SetCpuAffinity = 4,
    SetMemoryPriority = 5,
    Terminate = 6,
    Restart = 7,
    Log = 8,
    Execute = 9,
    Suspend = 10,
    Resume = 11
};
inline constexpr uint32_t PRIORITY_IDLE = 64;
inline constexpr uint32_t PRIORITY_BELOW_NORMAL = 16384;
inline constexpr uint32_t PRIORITY_NORMAL = 32;
inline constexpr uint32_t PRIORITY_ABOVE_NORMAL = 32768;
inline constexpr uint32_t PRIORITY_HIGH = 128;
inline constexpr uint32_t PRIORITY_REALTIME = 256;
inline constexpr uint32_t IO_PRIORITY_VERY_LOW = 0;
inline constexpr uint32_t IO_PRIORITY_LOW = 1;
inline constexpr uint32_t IO_PRIORITY_NORMAL = 2;
inline constexpr uint32_t IO_PRIORITY_HIGH = 3;
struct ProcessRule {
    std::string processPattern;
    RuleType type{RuleType::CpuPriority};
    uint64_t value{0};
    bool enabled{true};
    uint32_t triggerThreshold{0};
    uint32_t triggerDurationMs{0};
    RuleAction watchdogAction{RuleAction::None};
    std::string watchdogActionArg;
    uint64_t id{0};
    int workloadCondition{0};
    bool isWatchdog() const {
        return type == RuleType::WatchdogCpu || type == RuleType::WatchdogMemory;
    }
    bool matchesWorkload(Constants::WorkloadType current) const {
        if(workloadCondition <= 0) return true;
        return static_cast<int>(current) == workloadCondition;
    }
    bool matches(const std::string& processName) const;
};
} // namespace RAMFlux::Rules
