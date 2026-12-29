// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "BenchmarkAnalyzer.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace RAMFlux::Benchmark {
namespace Analyzer {

double mean(const std::vector<double>& values) {
    if(values.empty()) return 0.0;
    return std::accumulate(values.begin(), values.end(), 0.0) / values.size();
}

double median(std::vector<double> values) {
    if(values.empty()) return 0.0;
    std::sort(values.begin(), values.end());
    size_t n = values.size();
    if(n % 2 == 0) return (values[n / 2 - 1] + values[n / 2]) / 2.0;
    return values[n / 2];
}

double stddev(const std::vector<double>& values, double mean) {
    if(values.size() < 2) return 0.0;
    double accum = 0.0;
    for(double v : values) accum += (v - mean) * (v - mean);
    return std::sqrt(accum / (values.size() - 1));
}

double percentile(std::vector<double> values, double p) {
    if(values.empty()) return 0.0;
    std::sort(values.begin(), values.end());
    size_t n = values.size();
    double rank = (p / 100.0) * (n - 1);
    size_t lower = static_cast<size_t>(rank);
    size_t upper = (lower + 1 < n) ? lower + 1 : lower;
    double frac = rank - lower;
    return values[lower] + frac * (values[upper] - values[lower]);
}

PhaseStats calculateStats(const std::vector<BenchmarkSample>& samples) {
    PhaseStats stats;
    if(samples.empty()) return stats;
    stats.sampleCount = static_cast<int>(samples.size());
    std::vector<double> usedRamGB, freeRamGB, standbyGB, hardFaults, pressureScore, compressedGB, cpuUsage, pageFileGB, commitRatio, diskQueue;
    for(const auto& s : samples) {
        usedRamGB.push_back(static_cast<double>(s.usedRam) / (1024.0 * 1024 * 1024));
        freeRamGB.push_back(static_cast<double>(s.freeRam) / (1024.0 * 1024 * 1024));
        standbyGB.push_back(static_cast<double>(s.standbyMemory) / (1024.0 * 1024 * 1024));
        hardFaults.push_back(static_cast<double>(s.hardFaultsPerSec));
        pressureScore.push_back(static_cast<double>(s.pressureScore));
        compressedGB.push_back(static_cast<double>(s.compressedMemory) / (1024.0 * 1024 * 1024));
        cpuUsage.push_back(s.cpuUsage);
        pageFileGB.push_back(static_cast<double>(s.usedPageFile) / (1024.0 * 1024 * 1024));
        double cr = (s.totalRam > 0) ? (static_cast<double>(s.committedMemory) / s.totalRam) * 100.0 : 0.0;
        commitRatio.push_back(cr);
        diskQueue.push_back(static_cast<double>(s.diskQueueLength));
    }
    stats.usedRamGB_mean = mean(usedRamGB);
    stats.usedRamGB_median = median(usedRamGB);
    stats.usedRamGB_stddev = stddev(usedRamGB, stats.usedRamGB_mean);
    stats.usedRamGB_min = *std::min_element(usedRamGB.begin(), usedRamGB.end());
    stats.usedRamGB_max = *std::max_element(usedRamGB.begin(), usedRamGB.end());
    stats.usedRamGB_p5 = percentile(usedRamGB, 5.0);
    stats.usedRamGB_p95 = percentile(usedRamGB, 95.0);
    stats.freeRamGB_mean = mean(freeRamGB);
    stats.freeRamGB_stddev = stddev(freeRamGB, stats.freeRamGB_mean);
    stats.standbyGB_mean = mean(standbyGB);
    stats.standbyGB_stddev = stddev(standbyGB, stats.standbyGB_mean);
    stats.hardFaults_mean = mean(hardFaults);
    stats.hardFaults_stddev = stddev(hardFaults, stats.hardFaults_mean);
    stats.pressureScore_mean = mean(pressureScore);
    stats.pressureScore_stddev = stddev(pressureScore, stats.pressureScore_mean);
    stats.compressedGB_mean = mean(compressedGB);
    stats.cpuUsage_mean = mean(cpuUsage);
    stats.pageFileGB_mean = mean(pageFileGB);
    stats.commitRatio_mean = mean(commitRatio);
    stats.diskQueue_mean = mean(diskQueue);
    return stats;
}

void computeReport(BenchmarkReport& report, const std::vector<BenchmarkSample>& samples) {
    std::vector<BenchmarkSample> baseline, pressure, postOpt, warmup;
    for(const auto& s : samples) {
        switch(s.phase) {
            case 0: warmup.push_back(s); break;
            case 1: baseline.push_back(s); break;
            case 2: pressure.push_back(s); break;
            case 4: postOpt.push_back(s); break;
            default: break;
        }
    }
    report.warmupStats = calculateStats(warmup);
    report.warmupStats.phaseName = "Warmup";
    report.baselineStats = calculateStats(baseline);
    report.baselineStats.phaseName = "Baseline";
    report.pressureStats = calculateStats(pressure);
    report.pressureStats.phaseName = "Pressure";
    report.postOptStats = calculateStats(postOpt);
    report.postOptStats.phaseName = "Post-Optimization";

    // Without both phases there is no valid baseline comparison: keep every
    // derived metric at zero instead of reporting a misleading delta.
    if(report.baselineStats.sampleCount == 0 || report.postOptStats.sampleCount == 0) {
        report.avgMemoryRecoveredGB = 0.0;
        report.avgStandbyReductionGB = 0.0;
        report.freeMemImprovementPct = 0.0;
        report.standbyReductionPct = 0.0;
        report.hardFaultChangePct = 0.0;
        report.pressureReductionPct = 0.0;
        report.hardFaultsDelta = 0.0;
        report.standbyReclaimedBytes = 0;
        report.efficiencyScore = 0.0;
        report.rawSamples = samples;
        report.totalBytesRecovered = 0;
        for(const auto& s : samples) {
            if(s.bytesRecovered > 0) report.totalBytesRecovered += s.bytesRecovered;
        }
        return;
    }

    report.avgMemoryRecoveredGB = report.postOptStats.freeRamGB_mean - report.baselineStats.freeRamGB_mean;
    if(report.avgMemoryRecoveredGB < 0) report.avgMemoryRecoveredGB = 0;
    report.avgStandbyReductionGB = report.baselineStats.standbyGB_mean - report.postOptStats.standbyGB_mean;
    if(report.avgStandbyReductionGB < 0) report.avgStandbyReductionGB = 0;

    report.freeMemImprovementPct = 0.0;
    if(report.baselineStats.freeRamGB_mean > 0) {
        report.freeMemImprovementPct = ((report.postOptStats.freeRamGB_mean - report.baselineStats.freeRamGB_mean) / report.baselineStats.freeRamGB_mean) * 100.0;
    }
    report.standbyReductionPct = 0.0;
    if(report.baselineStats.standbyGB_mean > 0) {
        report.standbyReductionPct = ((report.baselineStats.standbyGB_mean - report.postOptStats.standbyGB_mean) / report.baselineStats.standbyGB_mean) * 100.0;
    }
    report.hardFaultChangePct = 0.0;
    if(report.baselineStats.hardFaults_mean > 0) {
        report.hardFaultChangePct = ((report.postOptStats.hardFaults_mean - report.baselineStats.hardFaults_mean) / report.baselineStats.hardFaults_mean) * 100.0;
    }
    report.pressureReductionPct = 0.0;
    if(report.baselineStats.pressureScore_mean > 0) {
        report.pressureReductionPct = ((report.baselineStats.pressureScore_mean - report.postOptStats.pressureScore_mean) / report.baselineStats.pressureScore_mean) * 100.0;
    }

    // Absolute metrics (always finite even with an empty baseline).
    report.hardFaultsDelta = report.postOptStats.hardFaults_mean - report.baselineStats.hardFaults_mean;
    const double standbyReclaimedGB = std::max(0.0,
        report.baselineStats.standbyGB_mean - report.postOptStats.standbyGB_mean);
    report.standbyReclaimedBytes = static_cast<uint64_t>(
        std::llround(standbyReclaimedGB * 1024.0 * 1024.0 * 1024.0));

    double score = 0.0;
    score += std::clamp(report.freeMemImprovementPct / 20.0, 0.0, 25.0);
    score += std::clamp(report.standbyReductionPct / 20.0, 0.0, 25.0);
    score += std::clamp(-report.hardFaultChangePct / 10.0, 0.0, 25.0);
    score += std::clamp(report.pressureReductionPct / 10.0, 0.0, 25.0);
    report.efficiencyScore = score;

    report.rawSamples = samples;
    report.totalBytesRecovered = 0;
    for(const auto& s : samples) {
        if(s.bytesRecovered > 0) {
            report.totalBytesRecovered += s.bytesRecovered;
        }
    }
}

std::string sanitizeReportPrefix(const std::string& prefix) {
    std::string out = prefix;
    out.erase(std::remove_if(out.begin(), out.end(),
        [](char c) { return c == '\\' || c == '/' || c == ':'; }), out.end());
    size_t pos;
    while((pos = out.find("..")) != std::string::npos) out.replace(pos, 2, "");
    if(out.empty()) out = "benchmark";
    return out;
}

} // namespace Analyzer
} // namespace RAMFlux::Benchmark
