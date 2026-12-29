// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <vector>
#include <string>
#include <memory>
#include <atomic>
#include "BenchmarkTypes.h"
namespace RAMFlux::Benchmark {
class BenchmarkRunner {
public:
    explicit BenchmarkRunner(const BenchmarkConfig& config);
    ~BenchmarkRunner() = default;
    bool run();
    bool generateReport();
    const BenchmarkReport& report() const;
    // Optional external cancellation flag (shared with the GUI worker thread).
    void setCancelFlag(std::shared_ptr<std::atomic<bool>> flag);
    bool wasCancelled() const;
private:
    bool isCancelled() const;
    bool interruptibleSleep(int ms);
    BenchmarkConfig m_config;
    BenchmarkReport m_report;
    std::vector<BenchmarkSample> m_samples;
    std::chrono::steady_clock::time_point m_startTime;
    std::atomic<bool> m_cancelled{false};
    std::shared_ptr<std::atomic<bool>> m_externalCancel;
    bool runWarmup();
    bool runBaseline();
    bool runPressure();
    bool runOptimization();
    bool runPostOpt();
    BenchmarkSample takeSample(int phase);
    void computeReport();
    bool writeCSV(const std::string& path);
    bool writeJSON(const std::string& path);
    bool writeMarkdown(const std::string& path);
    bool ensureDirectoryExists(const std::string& dir);
    int m_allocFailCount{0};
};
} // namespace RAMFlux::Benchmark
