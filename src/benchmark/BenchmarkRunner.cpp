// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "BenchmarkRunner.h"
#include "BenchmarkAnalyzer.h"
#include "core/FluxCore.h"
#include "core/Logger.h"
#include "telemetry/FluxTelemetry.h"
#include "cleaner/FluxCleaner.h"
#include "optimizer/FluxOptimizer.h"
#include "telemetry/MemorySnapshot.h"
#include "ntapi/FluxNTAPI.h"
#include "shared/Constants.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <ctime>
#include <thread>
#include <numeric>
#include <filesystem>
namespace RAMFlux::Benchmark {
using RAMFlux::Core::Logger;
BenchmarkRunner::BenchmarkRunner(const BenchmarkConfig& config) : m_config(config) {}
void BenchmarkRunner::setCancelFlag(std::shared_ptr<std::atomic<bool>> flag) { m_externalCancel = std::move(flag); }
bool BenchmarkRunner::wasCancelled() const { return isCancelled(); }
bool BenchmarkRunner::isCancelled() const {
    return m_cancelled.load() || (m_externalCancel && m_externalCancel->load());
}
bool BenchmarkRunner::interruptibleSleep(int ms) {
    // Sleep in short slices so GUI cancellation is responsive.
    int remaining = ms;
    while(remaining > 0) {
        if(isCancelled()) return false;
        int slice = remaining > 50 ? 50 : remaining;
        std::this_thread::sleep_for(std::chrono::milliseconds(slice));
        remaining -= slice;
    }
    return !isCancelled();
}
bool BenchmarkRunner::run() {
    m_cancelled = false;
    m_allocFailCount = 0;
    m_samples.clear();
    Logger::instance().info("[Benchmark] Starting benchmark run");
    Logger::instance().info(std::string("[Benchmark] Baseline: ") + std::to_string(m_config.baselineDurationSec) + "s, Post-opt: " + std::to_string(m_config.postOptDurationSec) + "s");
    m_report.config = m_config;
    m_report.appVersion = Constants::APP_VERSION;
    auto now = std::chrono::system_clock::now();
    auto t = std::chrono::system_clock::to_time_t(now);
    std::tm tm;
    localtime_s(&tm, &t);
    std::ostringstream oss;
    oss << std::put_time(&tm, "%Y-%m-%d %H:%M:%S");
    m_report.timestamp = oss.str();
    m_startTime = std::chrono::steady_clock::now();
    Logger::instance().info("[Benchmark] Waiting for first valid telemetry sample...");
    {
        int waitLoops = 0;
        while (waitLoops < 50) {
            if (isCancelled()) return false;
            auto s = takeSample(-1);
            if (s.totalRam > 0 && s.freeRam > 0) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            waitLoops++;
        }
        if (waitLoops >= 50) {
            Logger::instance().error("[Benchmark] Timed out waiting for telemetry");
            return false;
        }
        Logger::instance().info("[Benchmark] Telemetry ready");
    }
    if (!m_config.skipWarmup) {
        Logger::instance().info("[Benchmark] Phase 0: Warmup");
        if (!runWarmup()) return false;
    }
    Logger::instance().info("[Benchmark] Phase 1: Baseline collection");
    if (!runBaseline()) return false;
    if (!m_config.skipPressure) {
        Logger::instance().info("[Benchmark] Phase 2: Memory pressure");
        if (!runPressure()) return false;
    }
    Logger::instance().info("[Benchmark] Phase 3: Optimization");
    if (!runOptimization()) return false;
    Logger::instance().info("[Benchmark] Phase 4: Post-optimization monitoring");
    if (!runPostOpt()) return false;
    computeReport();
    Logger::instance().info("[Benchmark] Benchmark complete");
    return true;
}
bool BenchmarkRunner::runWarmup() {
    auto end = std::chrono::steady_clock::now() + std::chrono::seconds(m_config.warmupDurationSec);
    while (std::chrono::steady_clock::now() < end) {
        if (isCancelled()) return false;
        m_samples.push_back(takeSample(0));
        if(!interruptibleSleep(m_config.tickIntervalMs)) return false;
    }
    return true;
}
bool BenchmarkRunner::runBaseline() {
    auto end = std::chrono::steady_clock::now() + std::chrono::seconds(m_config.baselineDurationSec);
    while (std::chrono::steady_clock::now() < end) {
        if (isCancelled()) return false;
        m_samples.push_back(takeSample(1));
        if(!interruptibleSleep(m_config.tickIntervalMs)) return false;
    }
    return true;
}
bool BenchmarkRunner::runPressure() {
    if (m_config.skipPressure) return true;
    Logger::instance().info("[Benchmark] Memory pressure phase: launching test allocators");
    std::vector<void*> allocs;
    uint64_t totalAllocated = 0;
    uint64_t targetBytes = 2ULL * 1024 * 1024 * 1024;
    auto pressureEnd = std::chrono::steady_clock::now() + std::chrono::seconds(m_config.pressureDurationSec);
    while (std::chrono::steady_clock::now() < pressureEnd) {
        if (isCancelled()) {
            for (auto p : allocs) VirtualFree(p, 0, MEM_RELEASE);
            return false;
        }
        if (totalAllocated < targetBytes) {
            void* mem = VirtualAlloc(nullptr, 64ULL * 1024 * 1024, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
            if (mem) {
                memset(mem, 0, 64ULL * 1024 * 1024);
                allocs.push_back(mem);
                totalAllocated += 64ULL * 1024 * 1024;
            } else {
                if(++m_allocFailCount >= 3) break;
            }
        }
        m_samples.push_back(takeSample(2));
        if(!interruptibleSleep(m_config.tickIntervalMs)) {
            for (auto p : allocs) VirtualFree(p, 0, MEM_RELEASE);
            return false;
        }
    }
    for (auto p : allocs) VirtualFree(p, 0, MEM_RELEASE);
    Logger::instance().info("[Benchmark] Pressure phase completed");
    return true;
}
bool BenchmarkRunner::runOptimization() {
    if (isCancelled()) return false;
    auto& core = Core::FluxCore::instance();
    auto* cleaner = dynamic_cast<Cleaner::FluxCleaner*>(core.moduleManager().getModule("FluxCleaner"));
    if (!cleaner) {
        Logger::instance().error("[Benchmark] FluxCleaner not available");
        return false;
    }
    BenchmarkSample before = takeSample(3);
    before.phase = 3;
    m_samples.push_back(before);
    cleaner->resetStats();
    Logger::instance().info("[Benchmark] Running deep clean...");
    bool ok = cleaner->deepClean();
    BenchmarkSample after = takeSample(3);
    after.phase = 3;
    auto stats = cleaner->stats();
    after.bytesRecovered = stats.bytesRecovered;
    after.freeRamAfter = after.freeRam;
    after.standbyAfter = after.standbyMemory;
    m_samples.push_back(after);
    Logger::instance().info(std::string("[Benchmark] Deep clean ") + (ok ? "done" : "partial") + ", recovered " + std::to_string(stats.bytesRecovered / (1024 * 1024)) + " MB");
    return true;
}
bool BenchmarkRunner::runPostOpt() {
    auto end = std::chrono::steady_clock::now() + std::chrono::seconds(m_config.postOptDurationSec);
    while (std::chrono::steady_clock::now() < end) {
        if (isCancelled()) return false;
        m_samples.push_back(takeSample(4));
        if(!interruptibleSleep(m_config.tickIntervalMs)) return false;
    }
    return true;
}
BenchmarkSample BenchmarkRunner::takeSample(int phase) {
    BenchmarkSample s;
    s.timestamp = std::chrono::steady_clock::now();
    s.elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(s.timestamp - m_startTime).count();
    s.phase = phase;
    auto& core = Core::FluxCore::instance();
    auto* telemetry = dynamic_cast<Telemetry::FluxTelemetry*>(core.moduleManager().getModule("FluxTelemetry"));
    if (telemetry) {
        auto snap = telemetry->lastSnapshot();
        s.totalRam = snap.totalRam;
        s.usedRam = snap.usedRam;
        s.freeRam = snap.freeRam;
        s.standbyMemory = snap.standbyMemory;
        s.modifiedMemory = snap.modifiedMemory;
        s.cachedMemory = snap.cachedMemory;
        s.compressedMemory = snap.compressedMemory;
        s.committedMemory = snap.committedMemory;
        s.hardFaultsPerSec = snap.hardFaultsPerSec;
        s.pressureScore = snap.pressureScore;
        s.cpuUsage = snap.cpuUsage;
        s.diskQueueLength = snap.diskQueueLength;
        s.compressionRatio = snap.compressionRatio;
        s.memoryLoad = snap.memoryLoad;
        s.usedPageFile = snap.usedPageFile;
        s.totalPageFile = snap.totalPageFile;
        s.kernelMemory = snap.kernelMemory;
    }
    return s;
}
void BenchmarkRunner::computeReport() {
    Analyzer::computeReport(m_report, m_samples);
}
bool BenchmarkRunner::generateReport() {
    if (!ensureDirectoryExists(m_config.outputDir)) return false;
    // Prevent path traversal: a malicious/unescaped reportPrefix must not be able to
    // escape outputDir (e.g. "..\evil"). Shared helper is unit-tested.
    std::string prefix = Analyzer::sanitizeReportPrefix(m_config.reportPrefix);
    std::string base = m_config.outputDir + "\\" + prefix;
    bool csvOk = writeCSV(base + ".csv");
    bool jsonOk = writeJSON(base + ".json");
    bool mdOk = writeMarkdown(base + "_report.md");
    Logger::instance().info(std::string("[Benchmark] Reports generated: ") + m_config.outputDir);
    Logger::instance().info(std::string("[Benchmark]   CSV: ") + (csvOk ? "OK" : "FAIL"));
    Logger::instance().info(std::string("[Benchmark]   JSON: ") + (jsonOk ? "OK" : "FAIL"));
    Logger::instance().info(std::string("[Benchmark]   Markdown: ") + (mdOk ? "OK" : "FAIL"));
    return csvOk || jsonOk || mdOk;
}
const BenchmarkReport& BenchmarkRunner::report() const { return m_report; }
bool BenchmarkRunner::writeCSV(const std::string& path) {
    std::ofstream f(path);
    if (!f.is_open()) {
        Logger::instance().error(std::string("[Benchmark] Failed to write CSV: ") + path);
        return false;
    }
    f << "elapsed_ms,phase,used_gb,free_gb,standby_gb,modified_gb,cached_gb,compressed_gb,"
      << "committed_gb,hard_faults,pressure_score,cpu_pct,disk_queue,compression_ratio,"
      << "memory_load_pct,used_pagefile_gb,total_pagefile_gb,kernel_gb\n";
    for (const auto& s : m_samples) {
        f << s.elapsedMs << ","
          << s.phase << ","
          << (s.usedRam / 1.0e9) << ","
          << (s.freeRam / 1.0e9) << ","
          << (s.standbyMemory / 1.0e9) << ","
          << (s.modifiedMemory / 1.0e9) << ","
          << (s.cachedMemory / 1.0e9) << ","
          << (s.compressedMemory / 1.0e9) << ","
          << (s.committedMemory / 1.0e9) << ","
          << s.hardFaultsPerSec << ","
          << s.pressureScore << ","
          << s.cpuUsage << ","
          << s.diskQueueLength << ","
          << s.compressionRatio << ","
          << s.memoryLoad << ","
          << (s.usedPageFile / 1.0e9) << ","
          << (s.totalPageFile / 1.0e9) << ","
          << (s.kernelMemory / 1.0e9) << "\n";
    }
    return true;
}
bool BenchmarkRunner::writeJSON(const std::string& path) {
    std::ofstream f(path);
    if (!f.is_open()) {
        Logger::instance().error(std::string("[Benchmark] Failed to write JSON: ") + path);
        return false;
    }
    auto phaseToJson = [&f](const std::string& name, const PhaseStats& ps) {
        if (ps.sampleCount == 0) return;
        f << "      \"" << name << "\": {\n";
        f << "        \"sampleCount\": " << ps.sampleCount << ",\n";
        auto w = [&f](const std::string& k, double v) { f << "        \"" << k << "\": " << v << ",\n"; };
        w("usedRamGB_mean", ps.usedRamGB_mean);
        w("usedRamGB_median", ps.usedRamGB_median);
        w("usedRamGB_stddev", ps.usedRamGB_stddev);
        w("usedRamGB_min", ps.usedRamGB_min);
        w("usedRamGB_max", ps.usedRamGB_max);
        w("usedRamGB_p5", ps.usedRamGB_p5);
        w("usedRamGB_p95", ps.usedRamGB_p95);
        w("freeRamGB_mean", ps.freeRamGB_mean);
        w("freeRamGB_stddev", ps.freeRamGB_stddev);
        w("standbyGB_mean", ps.standbyGB_mean);
        w("standbyGB_stddev", ps.standbyGB_stddev);
        w("hardFaults_mean", ps.hardFaults_mean);
        w("hardFaults_stddev", ps.hardFaults_stddev);
        w("pressureScore_mean", ps.pressureScore_mean);
        w("pressureScore_stddev", ps.pressureScore_stddev);
        w("compressedGB_mean", ps.compressedGB_mean);
        w("cpuUsage_mean", ps.cpuUsage_mean);
        w("pageFileGB_mean", ps.pageFileGB_mean);
        w("commitRatio_mean", ps.commitRatio_mean);
        f << "        \"diskQueue_mean\": " << ps.diskQueue_mean << "\n";
        f << "      },\n";
    };
    f << "{\n";
    f << "  \"appVersion\": \"" << m_report.appVersion << "\",\n";
    f << "  \"timestamp\": \"" << m_report.timestamp << "\",\n";
    f << "  \"totalBytesRecovered\": " << m_report.totalBytesRecovered << ",\n";
    f << "  \"efficiencyScore\": " << m_report.efficiencyScore << ",\n";
    f << "  \"freeMemImprovementPct\": " << m_report.freeMemImprovementPct << ",\n";
    f << "  \"standbyReductionPct\": " << m_report.standbyReductionPct << ",\n";
    f << "  \"hardFaultChangePct\": " << m_report.hardFaultChangePct << ",\n";
    f << "  \"hardFaultsDelta\": " << m_report.hardFaultsDelta << ",\n";
    f << "  \"standbyReclaimedBytes\": " << m_report.standbyReclaimedBytes << ",\n";
    f << "  \"pressureReductionPct\": " << m_report.pressureReductionPct << ",\n";
    f << "  \"phases\": {\n";
    phaseToJson("warmup", m_report.warmupStats);
    phaseToJson("baseline", m_report.baselineStats);
    phaseToJson("pressure", m_report.pressureStats);
    auto& ps = m_report.postOptStats;
    f << "      \"postOptimization\": {\n";
    if (ps.sampleCount > 0) {
        f << "        \"sampleCount\": " << ps.sampleCount << ",\n";
        auto w = [&f](const std::string& k, double v) { f << "        \"" << k << "\": " << v << ",\n"; };
        w("usedRamGB_mean", ps.usedRamGB_mean);
        w("usedRamGB_median", ps.usedRamGB_median);
        w("usedRamGB_stddev", ps.usedRamGB_stddev);
        w("usedRamGB_min", ps.usedRamGB_min);
        w("usedRamGB_max", ps.usedRamGB_max);
        w("usedRamGB_p5", ps.usedRamGB_p5);
        w("usedRamGB_p95", ps.usedRamGB_p95);
        w("freeRamGB_mean", ps.freeRamGB_mean);
        w("freeRamGB_stddev", ps.freeRamGB_stddev);
        w("standbyGB_mean", ps.standbyGB_mean);
        w("standbyGB_stddev", ps.standbyGB_stddev);
        w("hardFaults_mean", ps.hardFaults_mean);
        w("hardFaults_stddev", ps.hardFaults_stddev);
        w("pressureScore_mean", ps.pressureScore_mean);
        w("pressureScore_stddev", ps.pressureScore_stddev);
        w("compressedGB_mean", ps.compressedGB_mean);
        w("cpuUsage_mean", ps.cpuUsage_mean);
        w("pageFileGB_mean", ps.pageFileGB_mean);
        w("commitRatio_mean", ps.commitRatio_mean);
        f << "        \"diskQueue_mean\": " << ps.diskQueue_mean << "\n";
    }
    f << "      }\n";
    f << "  },\n";
    f << "  \"config\": {\n";
    f << "    \"baselineDurationSec\": " << m_config.baselineDurationSec << ",\n";
    f << "    \"pressureDurationSec\": " << m_config.pressureDurationSec << ",\n";
    f << "    \"postOptDurationSec\": " << m_config.postOptDurationSec << ",\n";
    f << "    \"warmupDurationSec\": " << m_config.warmupDurationSec << ",\n";
    f << "    \"tickIntervalMs\": " << m_config.tickIntervalMs << ",\n";
    f << "    \"skipPressure\": " << (m_config.skipPressure ? "true" : "false") << ",\n";
    f << "    \"skipWarmup\": " << (m_config.skipWarmup ? "true" : "false") << "\n";
    f << "  }\n";
    f << "}\n";
    return true;
}
bool BenchmarkRunner::writeMarkdown(const std::string& path) {
    std::ofstream f(path);
    if (!f.is_open()) {
        Logger::instance().error(std::string("[Benchmark] Failed to write Markdown: ") + path);
        return false;
    }
    auto fmtGb = [](double gb) -> std::string {
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(2) << gb;
        return oss.str();
    };
    auto fmtPct = [](double pct) -> std::string {
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(1) << pct << "%";
        return oss.str();
    };
    auto fmtNum = [](double v) -> std::string {
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(2) << v;
        return oss.str();
    };
    f << "# RAMFlux Benchmark Report\n\n";
    f << "- **Version:** " << m_report.appVersion << "\n";
    f << "- **Date:** " << m_report.timestamp << "\n";
    f << "- **Baseline:** " << m_config.baselineDurationSec << "s @ " << m_config.tickIntervalMs << "ms ticks\n";
    f << "- **Post-Opt:** " << m_config.postOptDurationSec << "s @ " << m_config.tickIntervalMs << "ms ticks\n";
    f << "- **Total Samples:** " << m_samples.size() << "\n\n";
    f << "## Summary\n\n";
    f << "| Metric | Baseline | Post-Opt | Change |\n";
    f << "|--------|----------|----------|--------|\n";
    f << "| Free RAM (mean) | " << fmtGb(m_report.baselineStats.freeRamGB_mean) << " GB | " << fmtGb(m_report.postOptStats.freeRamGB_mean) << " GB | " << fmtPct(m_report.freeMemImprovementPct) << " |\n";
    f << "| Standby (mean) | " << fmtGb(m_report.baselineStats.standbyGB_mean) << " GB | " << fmtGb(m_report.postOptStats.standbyGB_mean) << " GB | " << fmtPct(m_report.standbyReductionPct) << " |\n";
    f << "| Hard Faults/s (mean) | " << fmtNum(m_report.baselineStats.hardFaults_mean) << " | " << fmtNum(m_report.postOptStats.hardFaults_mean) << " | " << fmtPct(m_report.hardFaultChangePct) << " |\n";
    f << "| Hard Faults Delta (absolute) | — | — | " << fmtNum(m_report.hardFaultsDelta) << " /s |\n";
    f << "| Standby Reclaimed (absolute) | — | — | " << (m_report.standbyReclaimedBytes / (1024 * 1024)) << " MB |\n";
    f << "| Pressure Score (mean) | " << fmtNum(m_report.baselineStats.pressureScore_mean) << " | " << fmtNum(m_report.postOptStats.pressureScore_mean) << " | " << fmtPct(m_report.pressureReductionPct) << " |\n";
    f << "| CPU Usage (mean) | " << fmtNum(m_report.baselineStats.cpuUsage_mean) << "% | " << fmtNum(m_report.postOptStats.cpuUsage_mean) << "% | — |\n";
    f << "| Efficiency Score | — | — | **" << fmtNum(m_report.efficiencyScore) << "/100** |\n\n";
    auto writePhaseTable = [&f, &fmtGb, &fmtNum](const std::string& title, const PhaseStats& ps) {
        if (ps.sampleCount == 0) return;
        f << "### " << title << "\n\n";
        f << "| Metric | Mean | Median | σ (StdDev) | Min | Max | P5 | P95 |\n";
        f << "|--------|------|--------|------------|-----|-----|----|-----|\n";
        f << "| Used RAM | " << fmtGb(ps.usedRamGB_mean) << " | " << fmtGb(ps.usedRamGB_median) << " | " << fmtGb(ps.usedRamGB_stddev) << " | " << fmtGb(ps.usedRamGB_min) << " | " << fmtGb(ps.usedRamGB_max) << " | " << fmtGb(ps.usedRamGB_p5) << " | " << fmtGb(ps.usedRamGB_p95) << " |\n";
        f << "| Free RAM | " << fmtGb(ps.freeRamGB_mean) << " | — | " << fmtGb(ps.freeRamGB_stddev) << " | — | — | — | — |\n";
        f << "| Standby | " << fmtGb(ps.standbyGB_mean) << " | — | " << fmtGb(ps.standbyGB_stddev) << " | — | — | — | — |\n";
        f << "| Hard Faults/s | " << fmtNum(ps.hardFaults_mean) << " | — | " << fmtNum(ps.hardFaults_stddev) << " | — | — | — | — |\n";
        f << "| Pressure Score | " << fmtNum(ps.pressureScore_mean) << " | — | " << fmtNum(ps.pressureScore_stddev) << " | — | — | — | — |\n";
        f << "| Compressed | " << fmtGb(ps.compressedGB_mean) << " | — | — | — | — | — | — |\n";
        f << "| CPU | " << fmtNum(ps.cpuUsage_mean) << "% | — | — | — | — | — | — |\n";
        f << "| Page File | " << fmtGb(ps.pageFileGB_mean) << " | — | — | — | — | — | — |\n";
        f << "| Commit Ratio | " << fmtNum(ps.commitRatio_mean) << "% | — | — | — | — | — | — |\n";
        f << "| Disk Queue | " << fmtNum(ps.diskQueue_mean) << " | — | — | — | — | — | — |\n\n";
    };
    writePhaseTable("Warmup Phase", m_report.warmupStats);
    writePhaseTable("Baseline Phase (pre-optimization)", m_report.baselineStats);
    writePhaseTable("Pressure Phase", m_report.pressureStats);
    writePhaseTable("Post-Optimization Phase", m_report.postOptStats);
    f << "## Optimization Impact\n\n";
    f << "- **Total Bytes Recovered:** " << (m_report.totalBytesRecovered / (1024 * 1024)) << " MB\n";
    f << "- **Free Memory Improvement:** " << fmtPct(m_report.freeMemImprovementPct) << "\n";
    f << "- **Standby List Reduction:** " << fmtPct(m_report.standbyReductionPct) << "\n";
    f << "- **Standby Reclaimed (absolute):** " << (m_report.standbyReclaimedBytes / (1024 * 1024)) << " MB (" << m_report.standbyReclaimedBytes << " bytes)\n";
    f << "- **Hard Fault Change:** " << fmtPct(m_report.hardFaultChangePct) << " (negative is better)\n";
    f << "- **Hard Faults Delta (absolute):** " << fmtNum(m_report.hardFaultsDelta) << " faults/s (Post-Opt minus Baseline; negative is better)\n";
    f << "- **Pressure Score Reduction:** " << fmtPct(m_report.pressureReductionPct) << "\n\n";
    f << "## Methodology\n\n";
    f << "1. **Warmup** (" << m_config.warmupDurationSec << "s): System stabilizes before measurement.\n";
    f << "2. **Baseline** (" << m_config.baselineDurationSec << "s): Metrics collected with no intervention.\n";
    f << "3. **Pressure** (" << m_config.pressureDurationSec << "s): Memory pressure applied via test allocations.\n";
    f << "4. **Optimization**: RAMFlux deep clean executed (standby purge, WS trim, modified list, file cache).\n";
    f << "5. **Post-Opt** (" << m_config.postOptDurationSec << "s): Metrics continue to monitor rebound and hard faults.\n\n";
    f << "All phases collect metrics at " << m_config.tickIntervalMs << "ms intervals. "
      << "Statistical analysis uses sample standard deviation (n-1). "
      << "Percentiles computed via linear interpolation.\n\n";
    f << "## Raw Data\n\n";
    f << "Full time-series data available in the companion CSV file: `" << m_config.reportPrefix << ".csv`\n";
    return true;
}
bool BenchmarkRunner::ensureDirectoryExists(const std::string& dir) {
    DWORD attrs = GetFileAttributesA(dir.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY)) return true;
    std::error_code ec;
    return std::filesystem::create_directories(dir, ec);
}
} // namespace RAMFlux::Benchmark
