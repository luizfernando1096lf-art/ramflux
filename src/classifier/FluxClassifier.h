// SPDX-License-Identifier: MIT
// Copyright (C) 2025 RAMFlux Technologies
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <deque>
#include <unordered_map>
#include <atomic>
#include <chrono>
#include <mutex>
#include "core/IModule.h"
namespace RAMFlux::Classifier {
enum class ProcessMemoryProfile {
    Unknown = 0,
    Steady,
    Burst,
    Periodic,
    Leaky
};
inline constexpr const char* ProcessMemoryProfileNames[] = {
    "Unknown", "Steady", "Burst", "Periodic", "Leaky"
};
struct ProcessClassification {
    uint32_t pid{0};
    std::string processName;
    ProcessMemoryProfile profile{ProcessMemoryProfile::Unknown};
    double confidence{0.0};
    double currentWsGB{0.0};
    double meanWsGB{0.0};
    double stddevWsGB{0.0};
    double growthRateMBperMin{0.0};
    double peakToMeanRatio{0.0};
    uint64_t sampleCount{0};
    bool shouldTrim{false};
    bool shouldMonitor{false};
    std::string recommendation;
};
struct ClassifierConfig {
    size_t maxSamplesPerProcess{60};
    std::chrono::seconds sampleInterval{30}; // matches FluxScheduler classification cadence (30s)
    double leakyGrowthThresholdMBperMin{50.0};
    double burstPeakToMeanRatio{2.0};
    double periodicCyclesRequired{3};
    uint64_t wsTrimThresholdBytes{100ULL * 1024 * 1024};
    int classificationIntervalMs{30000};
};
class FluxClassifier : public Core::IModule {
public:
    FluxClassifier();
    bool initialize() override;
    void shutdown() override;
    std::string name() const override;
    void recordSample(uint32_t pid, const std::string& processName, uint64_t workingSet);
    ProcessClassification classify(uint32_t pid);
    std::vector<ProcessClassification> classifyAll();
    ProcessMemoryProfile classifyPattern(const std::deque<uint64_t>& samples);
    void clearHistory(uint32_t pid);
    void setConfig(const ClassifierConfig& cfg);
    ClassifierConfig config() const;
    size_t trackedProcessCount() const;
private:
    ProcessClassification classifyImpl(uint32_t pid);
    struct ProcessHistory {
        std::string name;
        std::deque<uint64_t> wsSamples;
        std::chrono::steady_clock::time_point lastSampleTime;
        ProcessMemoryProfile lastProfile{ProcessMemoryProfile::Unknown};
    };
    std::unordered_map<uint32_t, ProcessHistory> m_history;
    ClassifierConfig m_config;
    uint32_t m_recordCounter{0};
    std::atomic<bool> m_initialized{false};
    mutable std::mutex m_mutex;
};
} // namespace RAMFlux::Classifier