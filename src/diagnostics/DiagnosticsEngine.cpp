// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "DiagnosticsEngine.h"
#include "telemetry/MemorySnapshot.h"
#include "telemetry/FluxTelemetry.h"
#include "leakhunter/LeakHunter.h"
#include "core/FluxCore.h"
#include "core/ModuleManager.h"
#include "core/Logger.h"
#include "scheduler/IoMonitor.h"
#include <windows.h>
#include <algorithm>
#include <numeric>
#include <cmath>

namespace RAMFlux::Diagnostics {

DiagnosticsEngine::DiagnosticsEngine() = default;
DiagnosticsEngine::~DiagnosticsEngine() { stop(); }

void DiagnosticsEngine::start() {
    if(m_running.exchange(true)) return;
    m_thread = std::thread(&DiagnosticsEngine::checkLoop, this);
}

void DiagnosticsEngine::stop() {
    m_running = false;
    if(m_thread.joinable()) m_thread.join();
}

void DiagnosticsEngine::setEnabled(bool enabled) { m_enabled = enabled; }
bool DiagnosticsEngine::isEnabled() const { return m_enabled.load(); }
void DiagnosticsEngine::setIntervalMs(int ms) { m_intervalMs = std::max(5000, ms); }

SystemHealthReport DiagnosticsEngine::lastReport() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_lastReport;
}

std::vector<double> DiagnosticsEngine::healthHistory() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_history;
}

uint64_t DiagnosticsEngine::onHealthUpdate(HealthCallback cb) {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto id = m_nextSubId++;
    m_subs.push_back({id, std::move(cb)});
    return id;
}

bool DiagnosticsEngine::unsubscribe(uint64_t id) {
    std::lock_guard<std::mutex> lock(m_mutex);
    for(auto it = m_subs.begin(); it != m_subs.end(); ++it) {
        if(it->id == id) {
            m_subs.erase(it);
            return true;
        }
    }
    return false;
}

void DiagnosticsEngine::checkLoop() {
    while(m_running) {
        if(!m_enabled.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(m_intervalMs.load()));
            continue;
        }
        auto rep = evaluate();
        std::vector<Sub> subsCopy;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_lastReport = rep;
            m_history.push_back(rep.overallScore);
            if(m_history.size() > m_maxHistory)
                m_history.erase(m_history.begin());
            subsCopy = m_subs;
        }
        for(auto& sub : subsCopy) sub.cb(rep);
        Core::Logger::instance().info("[Diagnostics] Health score: "
            + std::to_string(static_cast<int>(rep.overallScore)) + "% "
            + rep.overallStatus);
        std::this_thread::sleep_for(
            std::chrono::milliseconds(m_intervalMs.load()));
    }
}

SystemHealthReport DiagnosticsEngine::evaluate() {
    SystemHealthReport rep;
    rep.timestamp = std::chrono::steady_clock::now();
    auto* telemetry = dynamic_cast<Telemetry::FluxTelemetry*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxTelemetry"));
    if(telemetry) {
        auto snap = telemetry->lastSnapshot();
        rep.memory = evaluateMemoryHealth(snap);
    } else {
        rep.memory = evaluateMemoryHealthImpl(Telemetry::MemorySnapshot{});
    }
    rep.disk = evaluateDiskHealth();
    rep.io = evaluateIoHealth();
    rep.leaks = evaluateLeakHealth();
    rep.system = evaluateSystemHealth();
    rep.overallScore = computeOverall(rep);
    if(rep.overallScore >= 90) rep.overallStatus = "Good";
    else if(rep.overallScore >= 70) rep.overallStatus = "Fair";
    else if(rep.overallScore >= 50) rep.overallStatus = "Poor";
    else rep.overallStatus = "Critical";
    auto& recs = rep.recommendations;
    if(!rep.memory.warnings.empty()) recs.push_back("Memory: " + rep.memory.warnings[0]);
    if(!rep.disk.warnings.empty()) recs.push_back("Disk: " + rep.disk.warnings[0]);
    if(!rep.io.warnings.empty()) recs.push_back("I/O: " + rep.io.warnings[0]);
    if(!rep.leaks.warnings.empty()) recs.push_back("Leaks: " + rep.leaks.warnings[0]);
    if(!rep.system.warnings.empty()) recs.push_back("System: " + rep.system.warnings[0]);
    return rep;
}

CategoryHealth DiagnosticsEngine::evaluateMemoryHealthImpl(const Telemetry::MemorySnapshot& snap) {
    CategoryHealth mem;
    std::vector<std::string>& w = mem.warnings;
    auto sub = [](double x, double lo, double hi) -> double {
        if(x <= lo) return 100.0;
        if(x >= hi) return 0.0;
        return 100.0 * (hi - x) / (hi - lo);
    };
    auto pctInt = [](double ratio) -> int {
        return static_cast<int>(std::lround(ratio * 100.0));
    };

    double pressureSub = sub(static_cast<double>(snap.pressureScore), 40.0, 95.0);

    double commitSub = 100.0;
    if(snap.committedMemory > 0 && snap.commitLimit > 0) {
        double commitRatio = static_cast<double>(snap.committedMemory) / snap.commitLimit;
        commitSub = sub(commitRatio, 0.60, 0.95);
    }

    double faultSub = sub(static_cast<double>(snap.hardFaultsPerSec), 5.0, 150.0);

    double trendSub = sub(snap.pageFaultTrend, 0.10, 1.00);

    double pagefileSub = 100.0;
    if(snap.totalPageFile > 0) {
        double pfRatio = static_cast<double>(snap.usedPageFile) / snap.totalPageFile;
        pagefileSub = sub(pfRatio, 0.55, 0.95);
    }

    double poolSub = 100.0;
    if(snap.totalRam > 0) {
        double poolPct = static_cast<double>(snap.kernelNonpaged) / snap.totalRam * 100.0;
        poolSub = sub(poolPct, 0.5, 8.0);
    }

    double compressionSub = 100.0;
    if(snap.compressedMemory > 0) {
        double ratioSub = 100.0 - sub(snap.compressionRatio, 1.2, 2.5);
        double sizeSub = 100.0;
        if(snap.totalRam > 0) {
            double compPct = static_cast<double>(snap.compressedMemory) / snap.totalRam * 100.0;
            sizeSub = sub(compPct, 10.0, 35.0);
        }
        compressionSub = std::min(ratioSub, sizeSub);
    }

    mem.score = std::clamp(
        pressureSub * 0.35
        + commitSub * 0.20
        + faultSub * 0.15
        + trendSub * 0.10
        + pagefileSub * 0.10
        + poolSub * 0.05
        + compressionSub * 0.05,
        0.0, 100.0);

    if(snap.pressureScore >= 90) {
        w.push_back("Critical memory pressure (" + std::to_string(snap.pressureScore) + "%)");
    } else if(snap.pressureScore >= 75) {
        w.push_back("High memory pressure (" + std::to_string(snap.pressureScore) + "%) — consider cleaning standby list");
    } else if(snap.pressureScore >= 55) {
        w.push_back("Elevated memory pressure (" + std::to_string(snap.pressureScore) + "%)");
    }
    if(snap.hardFaultsPerSec > 100) {
        w.push_back("Elevated hard faults (" + std::to_string(snap.hardFaultsPerSec) + "/s)");
    } else if(snap.hardFaultsPerSec > 40) {
        w.push_back("Rising hard faults (" + std::to_string(snap.hardFaultsPerSec) + "/s)");
    }
    if(snap.pageFaultTrend > 0.30) {
        w.push_back("Page fault rate trending up (+" + std::to_string(pctInt(snap.pageFaultTrend)) + "%/min)");
    }
    if(snap.committedMemory > 0 && snap.commitLimit > 0) {
        double commitRatio = static_cast<double>(snap.committedMemory) / snap.commitLimit;
        if(commitRatio > 0.90) {
            w.push_back("Commit charge at " + std::to_string(pctInt(commitRatio)) + "% — risk of out-of-memory");
        } else if(commitRatio > 0.75) {
            w.push_back("Commit charge at " + std::to_string(pctInt(commitRatio)) + "%");
        }
    }
    if(snap.totalPageFile > 0) {
        double pfRatio = static_cast<double>(snap.usedPageFile) / snap.totalPageFile;
        if(pfRatio > 0.85) {
            w.push_back("Page file nearly full (" + std::to_string(pctInt(pfRatio)) + "%)");
        }
    }
    if(snap.totalRam > 0 && snap.kernelNonpaged > 0) {
        double poolPct = static_cast<double>(snap.kernelNonpaged) / snap.totalRam * 100.0;
        if(poolPct > 3.0) {
            w.push_back("Kernel nonpaged pool elevated (" + std::to_string(static_cast<int>(poolPct)) + "% of RAM)");
        }
    }
    if(snap.compressedMemory > 0 && snap.totalRam > 0) {
        double compPct = static_cast<double>(snap.compressedMemory) / snap.totalRam * 100.0;
        if(compPct > 15.0) {
            w.push_back("Compressed memory is " + std::to_string(static_cast<int>(compPct)) + "% of RAM (ratio "
                + std::to_string(snap.compressionRatio) + ")");
        }
    }
    if(snap.standbyMemory > 0 && snap.totalRam > 0) {
        double standbyGB = snap.standbyRamGB();
        double standbyPct = static_cast<double>(snap.standbyMemory) / snap.totalRam * 100.0;
        if(standbyGB > 4.0 && standbyPct > 10.0 && snap.pressureScore >= 75) {
            w.push_back(std::to_string(static_cast<int>(standbyGB))
                + " GB standby memory reclaimable under pressure");
        }
    }
    if(mem.score >= 90) mem.status = "Good";
    else if(mem.score >= 70) mem.status = "Fair";
    else if(mem.score >= 50) mem.status = "Poor";
    else mem.status = "Critical";
    return mem;
}

CategoryHealth DiagnosticsEngine::evaluateMemoryHealth(const Telemetry::MemorySnapshot& snap) {
    return evaluateMemoryHealthImpl(snap);
}

CategoryHealth DiagnosticsEngine::evaluateDiskHealth() {
    CategoryHealth disk;
    ULARGE_INTEGER freeBytes, totalBytes;
    if(GetDiskFreeSpaceExW(L"C:\\", &freeBytes, &totalBytes, nullptr)) {
        double freeGB = static_cast<double>(freeBytes.QuadPart) / (1024.0*1024*1024);
        double totalGB = static_cast<double>(totalBytes.QuadPart) / (1024.0*1024*1024);
        double freePct = totalGB > 0 ? (freeGB / totalGB) * 100.0 : 0;
        if(freeGB < 5.0) {
            disk.score = std::max(10.0, freePct * 2);
            disk.warnings.push_back("Critical: only " + std::to_string(static_cast<int>(freeGB)) + "GB free on C:\\");
        } else if(freeGB < 20.0) {
            disk.score = std::max(40.0, freePct * 3);
            disk.warnings.push_back("Low disk space: " + std::to_string(static_cast<int>(freeGB)) + "GB free (" + std::to_string(static_cast<int>(freePct)) + "%)");
        } else {
            disk.score = std::min(100.0, freePct * 1.5);
        }
    }
    if(disk.score >= 90) disk.status = "Good";
    else if(disk.score >= 70) disk.status = "Fair";
    else if(disk.score >= 50) disk.status = "Poor";
    else disk.status = "Critical";
    return disk;
}

CategoryHealth DiagnosticsEngine::evaluateIoHealth() {
    CategoryHealth io;
    auto* core = &Core::FluxCore::instance();
    auto* mm = core ? &core->moduleManager() : nullptr;
    auto* iomon = mm ? dynamic_cast<Scheduler::IoMonitor*>(mm->getModule("IoMonitor")) : nullptr;
    if(iomon) {
        double queue = NtApi::getDiskQueueLength();
        if(queue > 5.0) {
            io.score = std::max(10.0, 100.0 - queue * 10);
            io.warnings.push_back("Disk queue very high (" + std::to_string(static_cast<int>(queue)) + ")");
        } else if(queue > 2.0) {
            io.score = std::max(50.0, 100.0 - queue * 15);
            io.warnings.push_back("Elevated disk queue (" + std::to_string(static_cast<int>(queue)) + ")");
        } else {
            io.score = 100.0 - queue * 5;
        }
    } else {
        io.score = 90.0;
    }
    if(io.score >= 90) io.status = "Good";
    else if(io.score >= 70) io.status = "Fair";
    else if(io.score >= 50) io.status = "Poor";
    else io.status = "Critical";
    return io;
}

CategoryHealth DiagnosticsEngine::evaluateLeakHealth() {
    CategoryHealth leaks;
    auto* mm = &Core::FluxCore::instance().moduleManager();
    auto* hunter = mm ? dynamic_cast<LeakHunter::LeakHunter*>(mm->getModule("LeakHunter")) : nullptr;
    if(hunter) {
        auto reports = hunter->getActiveLeaks(100);
        if(!reports.empty()) {
            int suspicious = 0;
            uint64_t totalGrowth = 0;
            for(auto& r : reports) {
                if(r.suspicious) suspicious++;
                totalGrowth += r.growthBytes;
            }
            double growthMB = static_cast<double>(totalGrowth) / (1024.0*1024);
            leaks.score = std::max(10.0, 100.0 - suspicious * 15.0 - growthMB * 0.1);
            leaks.warnings.push_back(std::to_string(suspicious) + " suspicious leaks detected (~"
                + std::to_string(static_cast<int>(growthMB)) + "MB total)");
        }
    }
    if(leaks.score >= 90) { leaks.status = "Good"; }
    else if(leaks.score >= 70) { leaks.status = "Fair"; }
    else if(leaks.score >= 50) { leaks.status = "Poor"; }
    else { leaks.status = "Critical"; }
    return leaks;
}

CategoryHealth DiagnosticsEngine::evaluateSystemHealth() {
    CategoryHealth sys;
    MEMORYSTATUSEX ms;
    ms.dwLength = sizeof(ms);
    if(GlobalMemoryStatusEx(&ms)) {
        double load = static_cast<double>(ms.dwMemoryLoad);
        sys.score = 100.0 - (load * 0.3);
    }
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    if(si.dwNumberOfProcessors <= 2) {
        sys.score = std::max(sys.score - 5.0, 0.0);
    }
    if(sys.score >= 90) sys.status = "Good";
    else if(sys.score >= 70) sys.status = "Fair";
    else if(sys.score >= 50) sys.status = "Poor";
    else sys.status = "Critical";
    return sys;
}

double DiagnosticsEngine::computeOverall(const SystemHealthReport& rep) {
    return rep.memory.score * 0.35
         + rep.disk.score * 0.15
         + rep.io.score * 0.15
         + rep.leaks.score * 0.20
         + rep.system.score * 0.15;
}

} // namespace RAMFlux::Diagnostics
