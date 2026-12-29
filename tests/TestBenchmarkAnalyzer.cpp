// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "TestBenchmarkAnalyzer.h"
#include "benchmark/BenchmarkAnalyzer.h"
#include <QTest>
#include <cmath>

using namespace RAMFlux::Benchmark;
using namespace RAMFlux::Benchmark::Analyzer;

namespace {
BenchmarkSample makeSample(int phase, uint64_t freeRam, uint64_t standby,
                           uint64_t hardFaults, uint64_t pressure,
                           uint64_t bytesRecovered = 0) {
    BenchmarkSample s;
    s.phase = phase;
    s.totalRam = 16ULL * 1024 * 1024 * 1024;
    s.usedRam = s.totalRam - freeRam;
    s.freeRam = freeRam;
    s.standbyMemory = standby;
    s.hardFaultsPerSec = hardFaults;
    s.pressureScore = pressure;
    s.bytesRecovered = bytesRecovered;
    return s;
}
constexpr uint64_t MB = 1024ULL * 1024ULL;
constexpr uint64_t GB = 1024ULL * 1024ULL * 1024ULL;
} // namespace

void TestBenchmarkAnalyzer::testStatisticsHelpers() {
    const std::vector<double> v{2.0, 4.0, 4.0, 4.0, 5.0, 5.0, 7.0, 9.0};
    QCOMPARE(mean(v), 5.0);
    QCOMPARE(median(v), 4.5);
    QCOMPARE(median(std::vector<double>{1.0, 3.0, 5.0}), 3.0);
    // Sample standard deviation (n-1)
    const auto sd = stddev(v, mean(v));
    QVERIFY(std::fabs(sd - std::sqrt(32.0 / 7.0)) < 1e-9);
    QCOMPARE(stddev(std::vector<double>{42.0}, 42.0), 0.0);
    QCOMPARE(percentile(v, 0.0), 2.0);
    QCOMPARE(percentile(v, 100.0), 9.0);
    // Linear interpolation: rank = 0.5 * (8 - 1) = 3.5 -> between 4 and 5
    QCOMPARE(percentile(v, 50.0), 4.5);
}

void TestBenchmarkAnalyzer::testStatisticsHelpersEmpty() {
    const std::vector<double> empty;
    QCOMPARE(mean(empty), 0.0);
    QCOMPARE(median(empty), 0.0);
    QCOMPARE(stddev(empty, 0.0), 0.0);
    QCOMPARE(percentile(empty, 50.0), 0.0);
}

void TestBenchmarkAnalyzer::testCalculateStats() {
    std::vector<BenchmarkSample> samples{
        makeSample(1, 4 * GB, 2 * GB, 10, 30),
        makeSample(1, 6 * GB, 4 * GB, 30, 50)
    };
    samples[0].totalRam = 16 * GB;
    samples[0].usedRam = 12 * GB;
    samples[0].cpuUsage = 10.0;
    samples[0].diskQueueLength = 1.0;
    samples[1].totalRam = 16 * GB;
    samples[1].usedRam = 8 * GB;
    samples[1].cpuUsage = 30.0;
    samples[1].diskQueueLength = 3.0;

    const PhaseStats st = calculateStats(samples);
    QCOMPARE(st.sampleCount, 2);
    QCOMPARE(st.freeRamGB_mean, 5.0);
    QCOMPARE(st.standbyGB_mean, 3.0);
    QCOMPARE(st.hardFaults_mean, 20.0);
    QCOMPARE(st.pressureScore_mean, 40.0);
    QCOMPARE(st.cpuUsage_mean, 20.0);
    QCOMPARE(st.diskQueue_mean, 2.0);
    QCOMPARE(st.usedRamGB_mean, 10.0);
    QCOMPARE(st.usedRamGB_median, 10.0);
    QCOMPARE(st.usedRamGB_min, 8.0);
    QCOMPARE(st.usedRamGB_max, 12.0);

    const PhaseStats empty = calculateStats({});
    QCOMPARE(empty.sampleCount, 0);
    QCOMPARE(empty.freeRamGB_mean, 0.0);
}

void TestBenchmarkAnalyzer::testComputeReportAbsoluteMetrics() {
    std::vector<BenchmarkSample> samples;
    // Warmup (phase 0), baseline (1), pressure (2), post-opt (4)
    samples.push_back(makeSample(0, 4 * GB, 6 * GB, 999, 99));
    samples.push_back(makeSample(1, 4 * GB, 5 * GB, 100, 60));
    samples.push_back(makeSample(1, 4 * GB, 5 * GB, 100, 60));
    samples.push_back(makeSample(2, 2 * GB, 2 * GB, 300, 90));
    samples.push_back(makeSample(4, 6 * GB, 2 * GB, 70, 30, 10 * MB));
    samples.push_back(makeSample(4, 6 * GB, 2 * GB, 70, 30, 5 * MB));

    BenchmarkReport report;
    report.appVersion = "test";
    computeReport(report, samples);

    QCOMPARE(report.warmupStats.phaseName, std::string("Warmup"));
    QCOMPARE(report.baselineStats.phaseName, std::string("Baseline"));
    QCOMPARE(report.pressureStats.phaseName, std::string("Pressure"));
    QCOMPARE(report.postOptStats.phaseName, std::string("Post-Optimization"));
    QCOMPARE(report.baselineStats.sampleCount, 2);
    QCOMPARE(report.postOptStats.sampleCount, 2);

    // Absolute deltas
    QCOMPARE(report.avgMemoryRecoveredGB, 2.0);
    QCOMPARE(report.avgStandbyReductionGB, 3.0);
    QCOMPARE(report.hardFaultsDelta, -30.0);
    QCOMPARE(report.standbyReclaimedBytes, 3ULL * GB);
    QCOMPARE(report.totalBytesRecovered, 15ULL * MB);

    // Percentages
    QCOMPARE(report.freeMemImprovementPct, 50.0);
    QCOMPARE(report.standbyReductionPct, 60.0);
    QCOMPARE(report.hardFaultChangePct, -30.0);
    QCOMPARE(report.pressureReductionPct, 50.0);

    // Score: 50/20 -> 2.5 (clamped 2.5), 60/20 -> 3.0, 30/10 -> 3.0, 50/10 -> 5.0
    QCOMPARE(report.efficiencyScore, 2.5 + 3.0 + 3.0 + 5.0);
    QCOMPARE(report.rawSamples.size(), samples.size());
    QCOMPARE(report.appVersion, std::string("test"));
}

void TestBenchmarkAnalyzer::testComputeReportClampsNegativeStandby() {
    std::vector<BenchmarkSample> samples{
        makeSample(1, 6 * GB, 2 * GB, 10, 20),
        makeSample(4, 4 * GB, 5 * GB, 20, 20)
    };
    BenchmarkReport report;
    computeReport(report, samples);
    QCOMPARE(report.avgMemoryRecoveredGB, 0.0);
    QCOMPARE(report.avgStandbyReductionGB, 0.0);
    QCOMPARE(report.standbyReclaimedBytes, 0ULL);
    // hardFaultsDelta stays positive (worse) while percentage is +100%
    QCOMPARE(report.hardFaultsDelta, 10.0);
    QCOMPARE(report.hardFaultChangePct, 100.0);
    QVERIFY(report.efficiencyScore >= 0.0);
    QVERIFY(report.efficiencyScore <= 100.0);
}

void TestBenchmarkAnalyzer::testComputeReportMissingPhases() {
    std::vector<BenchmarkSample> samples{makeSample(1, 4 * GB, 5 * GB, 100, 60)};
    BenchmarkReport report;
    report.avgMemoryRecoveredGB = 9.0;
    report.hardFaultsDelta = 9.0;
    report.standbyReclaimedBytes = 123;
    report.efficiencyScore = 50.0;
    computeReport(report, samples);
    QCOMPARE(report.avgMemoryRecoveredGB, 0.0);
    QCOMPARE(report.avgStandbyReductionGB, 0.0);
    QCOMPARE(report.hardFaultsDelta, 0.0);
    QCOMPARE(report.standbyReclaimedBytes, 0ULL);
    QCOMPARE(report.efficiencyScore, 0.0);
    QCOMPARE(report.totalBytesRecovered, 0ULL);
    QCOMPARE(report.baselineStats.sampleCount, 1);
    QCOMPARE(report.postOptStats.sampleCount, 0);
}

void TestBenchmarkAnalyzer::testSanitizeReportPrefix() {
    QCOMPARE(sanitizeReportPrefix("hello"), std::string("hello"));
    QCOMPARE(sanitizeReportPrefix("..\\evil/path:name"), std::string("evilpathname"));
    // Repeated ".." removal empties these, falling back to "benchmark".
    QCOMPARE(sanitizeReportPrefix("...."), std::string("benchmark"));
    QCOMPARE(sanitizeReportPrefix("..."), std::string("."));
    QCOMPARE(sanitizeReportPrefix("C:\\Windows\\System32"), std::string("CWindowsSystem32"));
    QCOMPARE(sanitizeReportPrefix("a..b"), std::string("ab"));
}
