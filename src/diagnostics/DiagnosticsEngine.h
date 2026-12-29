// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <cstdint>
#include "shared/Constants.h"
namespace RAMFlux::Telemetry { struct MemorySnapshot; }
namespace RAMFlux::LeakHunter { class LeakHunter; struct LeakReport; }
namespace RAMFlux::Scheduler { class IoMonitor; }

namespace RAMFlux::Diagnostics {

struct CategoryHealth {
    double score{100.0};
    std::string status{"Good"};
    std::vector<std::string> warnings;
};

struct SystemHealthReport {
    CategoryHealth memory;
    CategoryHealth disk;
    CategoryHealth io;
    CategoryHealth leaks;
    CategoryHealth system;
    double overallScore{100.0};
    std::string overallStatus{"Good"};
    std::vector<std::string> recommendations;
    std::chrono::steady_clock::time_point timestamp;
};

class DiagnosticsEngine {
public:
    DiagnosticsEngine();
    ~DiagnosticsEngine();
    void start();
    void stop();
    void setEnabled(bool enabled);
    bool isEnabled() const;
    void setIntervalMs(int ms);
    SystemHealthReport lastReport() const;
    std::vector<double> healthHistory() const;
    DiagnosticsEngine(const DiagnosticsEngine&) = delete;
    DiagnosticsEngine& operator=(const DiagnosticsEngine&) = delete;

    using HealthCallback = std::function<void(const SystemHealthReport&)>;
    uint64_t onHealthUpdate(HealthCallback cb);
    bool unsubscribe(uint64_t id);

private:
    void checkLoop();
    SystemHealthReport evaluate();
    CategoryHealth evaluateMemoryHealth(const Telemetry::MemorySnapshot& snap);
    CategoryHealth evaluateDiskHealth();
    CategoryHealth evaluateIoHealth();
    CategoryHealth evaluateLeakHealth();
    CategoryHealth evaluateSystemHealth();
    double computeOverall(const SystemHealthReport& rep);
    CategoryHealth evaluateMemoryHealthImpl(const Telemetry::MemorySnapshot& snap);
    std::thread m_thread;
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_enabled{false};
    std::atomic<int> m_intervalMs{30000};
    mutable std::mutex m_mutex;
    SystemHealthReport m_lastReport;
    std::vector<double> m_history;
    size_t m_maxHistory{120};
    struct Sub { uint64_t id; HealthCallback cb; };
    std::vector<Sub> m_subs;
    uint64_t m_nextSubId{1};
};

} // namespace RAMFlux::Diagnostics
