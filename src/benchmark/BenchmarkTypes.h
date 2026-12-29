// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <chrono>
#include <QMetaType>
namespace RAMFlux::Benchmark {
struct BenchmarkConfig {
    int baselineDurationSec{60};
    int pressureDurationSec{30};
    int postOptDurationSec{120};
    int warmupDurationSec{10};
    int tickIntervalMs{1000};
    bool skipPressure{false};
    bool skipWarmup{false};
    bool verbose{false};
    std::string outputDir{".\\benchmark_results"};
    std::string reportPrefix{"RAMFlux_benchmark"};
};
struct BenchmarkSample {
    std::chrono::steady_clock::time_point timestamp;
    int64_t elapsedMs{0};
    int phase{0};
    uint64_t totalRam{0};
    uint64_t usedRam{0};
    uint64_t freeRam{0};
    uint64_t standbyMemory{0};
    uint64_t modifiedMemory{0};
    uint64_t cachedMemory{0};
    uint64_t compressedMemory{0};
    uint64_t committedMemory{0};
    uint64_t hardFaultsPerSec{0};
    uint64_t pressureScore{0};
    double cpuUsage{0.0};
    double diskQueueLength{0.0};
    double compressionRatio{0.0};
    uint64_t memoryLoad{0};
    uint64_t usedPageFile{0};
    uint64_t totalPageFile{0};
    uint64_t kernelMemory{0};
    uint64_t freeRamAfter{0};
    uint64_t standbyAfter{0};
    uint64_t bytesRecovered{0};
};
struct PhaseStats {
    std::string phaseName;
    int sampleCount{0};
    double usedRamGB_mean{0.0};
    double usedRamGB_median{0.0};
    double usedRamGB_stddev{0.0};
    double usedRamGB_min{0.0};
    double usedRamGB_max{0.0};
    double usedRamGB_p5{0.0};
    double usedRamGB_p95{0.0};
    double freeRamGB_mean{0.0};
    double freeRamGB_stddev{0.0};
    double standbyGB_mean{0.0};
    double standbyGB_stddev{0.0};
    double hardFaults_mean{0.0};
    double hardFaults_stddev{0.0};
    double pressureScore_mean{0.0};
    double pressureScore_stddev{0.0};
    double compressedGB_mean{0.0};
    double cpuUsage_mean{0.0};
    double pageFileGB_mean{0.0};
    double commitRatio_mean{0.0};
    double diskQueue_mean{0.0};
    uint64_t bytesRecovered{0};
    double freeMemDeltaGB{0.0};
    double standbyDeltaGB{0.0};
};
struct BenchmarkReport {
    std::string appVersion;
    std::string timestamp;
    BenchmarkConfig config;
    PhaseStats warmupStats;
    PhaseStats baselineStats;
    PhaseStats pressureStats;
    PhaseStats postOptStats;
    double avgMemoryRecoveredGB{0.0};
    double avgStandbyReductionGB{0.0};
    double freeMemImprovementPct{0.0};
    double standbyReductionPct{0.0};
    double hardFaultChangePct{0.0};
    double pressureReductionPct{0.0};
    double efficiencyScore{0.0};
    // Absolute metrics (v2.55.0): hardFaultsDelta is Post-Opt minus Baseline mean
    // (hard faults/s; negative means fewer faults after optimization).
    double hardFaultsDelta{0.0};
    // Absolute standby reclaimed, derived from the phase means (bytes, clamped >= 0).
    uint64_t standbyReclaimedBytes{0};
    uint64_t totalBytesRecovered{0};
    std::vector<BenchmarkSample> rawSamples;
};
} // namespace RAMFlux::Benchmark
Q_DECLARE_METATYPE(RAMFlux::Benchmark::BenchmarkReport)
