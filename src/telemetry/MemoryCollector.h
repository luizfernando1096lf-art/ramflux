// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include "MemorySnapshot.h"
#include <unordered_map>
namespace RAMFlux::Telemetry {
struct ProcessCpuSample {
    uint64_t kernelTime{0};
    uint64_t userTime{0};
    std::chrono::steady_clock::time_point sampleTime;
};
class MemoryCollector {
public:
    MemoryCollector();    MemorySnapshot collect();
    private:
    void collectProcesses(MemorySnapshot& snap);
    double computeProcessCpuPercent(uint32_t pid);
    uint64_t m_prevIdleTime{0};
    uint64_t m_prevKernelTime{0};
    uint64_t m_prevUserTime{0};
    std::chrono::steady_clock::time_point m_lastCpuTime;
    uint64_t m_lastPageFileSample{0};
    std::chrono::steady_clock::time_point m_lastPFTime;
    uint64_t m_prevFaultRate{0};
    int m_processScanCounter{3};
    std::vector<ProcessMemoryBreakdown> m_cachedTopProcesses;
    std::unordered_map<uint32_t, ProcessCpuSample> m_processCpuHistory;
};
} // namespace RAMFlux::Telemetry 