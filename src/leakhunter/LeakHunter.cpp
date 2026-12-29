// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "LeakHunter.h"
#include "core/EventBus.h"
#include "shared/Constants.h"
#include <windows.h>
#include <psapi.h>
#include <algorithm>
#include "core/Logger.h"
#include "process/ProcessCache.h"
#include <exception>
#include <unordered_set>
#include "shared/ProcessUtils.h"
namespace RAMFlux::LeakHunter {
using RAMFlux::Core::Logger;
inline constexpr uint64_t LEAK_MIN_GROWTH_WS = 50ULL * 1024 * 1024;
inline constexpr double LEAK_MIN_GROWTH_PCT = 20.0;
inline constexpr uint64_t LEAK_MIN_PRIVATE_GROWTH = 30ULL * 1024 * 1024;
inline constexpr double LEAK_ACCEL_THRESHOLD = 1.2;
inline constexpr int LEAK_MIN_SAMPLES = 5;
inline constexpr int LEAK_HEAP_REGION_WARN = 1000;
inline constexpr uint64_t LEAK_HEAP_SCAN_THRESHOLD = 20ULL * 1024 * 1024;
LeakHunter::LeakHunter() = default;
LeakHunter::~LeakHunter() {    shutdown();}
bool LeakHunter::initialize() {    Logger::instance().info("[LeakHunter] Initializing...");    m_running = true;    m_thread = std::thread(&LeakHunter::monitorLoop, this);    Logger::instance().info("[LeakHunter] Monitor thread started");    return true;}
void LeakHunter::shutdown() {
if(m_running.exchange(false)) {
if(m_thread.joinable()) {            m_thread.join();        }        Logger::instance().info("[LeakHunter] Shutdown complete");    }}
std::string LeakHunter::name() const {    return "LeakHunter";}
uint64_t LeakHunter::scanHeapRegions(HANDLE hProcess, int& regionCount) {
    uint64_t totalCommitted = 0;
    regionCount = 0;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    uintptr_t addr = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
    uintptr_t maxAddr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);
    MEMORY_BASIC_INFORMATION mbi;
    int maxRegions = 100000;
    while (addr < maxAddr && regionCount < maxRegions) {
        SIZE_T ret = VirtualQueryEx(hProcess, reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi));
        if (ret == 0) break;
        if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE) {
            totalCommitted += mbi.RegionSize;
            ++regionCount;
        }
        uintptr_t nextAddr = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if(nextAddr <= addr) break;
        addr = nextAddr;
    }
    return totalCommitted;
}
double LeakHunter::computeAcceleration(const std::vector<uint64_t>& samples, int window) {
    if (samples.size() < static_cast<size_t>(window + 2)) return 1.0;
    size_t split = samples.size() - static_cast<size_t>(window);
    auto calcAvgDelta = [&](size_t start, size_t end) -> double {
        if (end - start < 2) return 0.0;
        double total = 0.0;
        for (size_t i = start + 1; i < end; ++i) {
            total += static_cast<double>(static_cast<int64_t>(samples[i]) - static_cast<int64_t>(samples[i - 1]));
        }
        return total / static_cast<double>(end - start - 1);
    };
    double earlyDelta = calcAvgDelta(0, split);
    double recentDelta = calcAvgDelta(split, samples.size());
    if (earlyDelta <= 0.0) return 1.0;
    return recentDelta / earlyDelta;
}
LeakReport LeakHunter::analyzeProcess(uint32_t pid, const std::wstring& name, uint64_t currentWS, HANDLE hProcess) {
    LeakReport report;
    report.pid = pid;
    report.processName = name;
    report.currentWorkingSet = currentWS;
    report.detectedAt = std::chrono::steady_clock::now();
    uint64_t privateUsage = 0;
    int heapCount = 0;
    if (hProcess) {
        PROCESS_MEMORY_COUNTERS_EX pmcEx;
        pmcEx.cb = sizeof(PROCESS_MEMORY_COUNTERS_EX);
        if (GetProcessMemoryInfo(hProcess, reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&pmcEx), sizeof(pmcEx))) {
            privateUsage = pmcEx.PrivateUsage;
        }
        if (currentWS >= LEAK_HEAP_SCAN_THRESHOLD) {
            report.heapCommittedBytes = scanHeapRegions(hProcess, heapCount);
            report.heapRegionCount = heapCount;
        }
    }
    std::lock_guard<std::mutex> lock(m_dataMutex);
    auto& hist = m_history[pid];
    hist.samples.push_back(currentWS);
    hist.privateSamples.push_back(privateUsage);
    hist.name = name;
    if (hist.samples.size() == 1) {
        hist.firstSeen = std::chrono::steady_clock::now();
        hist.minWorkingSet = currentWS;
        hist.maxPrivateUsage = privateUsage;
    }
    hist.maxWorkingSet = std::max(hist.maxWorkingSet, currentWS);
    hist.minWorkingSet = std::min(hist.minWorkingSet, currentWS);
    hist.maxPrivateUsage = std::max(hist.maxPrivateUsage, privateUsage);
    if (hist.samples.size() > Constants::LEAK_HISTORY_SAMPLES) {
        hist.samples.erase(hist.samples.begin());
        hist.privateSamples.erase(hist.privateSamples.begin());
    }
    report.initialWorkingSet = hist.minWorkingSet;
    report.peakWorkingSet = hist.maxWorkingSet;
    report.sampleCount = static_cast<int>(hist.samples.size());
    report.heapAllocBase = hist.privateSamples.empty() ? 0 : hist.privateSamples.front();
    report.privatePeak = hist.maxPrivateUsage;
    if (hist.samples.size() >= static_cast<size_t>(LEAK_MIN_SAMPLES)) {
        uint64_t first = hist.samples.front();
        uint64_t last = hist.samples.back();
        report.growthBytes = (last > first) ? (last - first) : 0;
        if (first > 0) {
            report.growthPercent = (static_cast<double>(report.growthBytes) / first) * 100.0;
        }
        uint64_t privFirst = hist.privateSamples.front();
        uint64_t privLast = hist.privateSamples.back();
        report.privateGrowthBytes = (privLast > privFirst) ? (privLast - privFirst) : 0;
        report.accelFactor = computeAcceleration(hist.samples);
        bool wsSuspicious = (report.growthBytes >= LEAK_MIN_GROWTH_WS && report.growthPercent > LEAK_MIN_GROWTH_PCT);
        bool privSuspicious = (report.privateGrowthBytes >= LEAK_MIN_PRIVATE_GROWTH && report.accelFactor > LEAK_ACCEL_THRESHOLD);
        bool fragSuspicious = (report.heapRegionCount >= LEAK_HEAP_REGION_WARN && report.privateGrowthBytes >= LEAK_MIN_PRIVATE_GROWTH);
        bool privOnlySuspicious = (report.privateGrowthBytes > report.growthBytes * 2 && report.privateGrowthBytes >= LEAK_MIN_PRIVATE_GROWTH);
        report.suspicious = wsSuspicious || privSuspicious || fragSuspicious || privOnlySuspicious;
    }
    return report;
}
void LeakHunter::monitorLoop() {
    while (m_running) {
        try {
            if (!m_enabled) {
                std::this_thread::sleep_for(std::chrono::milliseconds(Constants::LEAK_CHECK_INTERVAL_MS));
                continue;
            }
            std::unordered_set<uint32_t> seenPids;
            auto entries = Process::ProcessCache::instance().processes();
            for (const auto& e : entries) {
                if(e.pid <= 4 || e.pid == GetCurrentProcessId()) continue;
                seenPids.insert(e.pid);
                struct HandleCloser { 
                    HANDLE h; 
                    explicit HandleCloser(HANDLE handle) : h(handle) {}
                    HandleCloser(const HandleCloser&) = delete;
                    HandleCloser& operator=(const HandleCloser&) = delete;
                    HandleCloser(HandleCloser&&) = delete;
                    HandleCloser& operator=(HandleCloser&&) = delete;
                    ~HandleCloser() { if(h) CloseHandle(h); } 
                };
            HandleCloser hCloser{OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, e.pid)};
            if (!hCloser.h) continue;
            if(!ProcessUtils::verifyProcessName(hCloser.h, e.name)) continue;
            if(ProcessUtils::isKnownCriticalProcess(e.name)) continue;
            PROCESS_MEMORY_COUNTERS pmc;
            pmc.cb = sizeof(PROCESS_MEMORY_COUNTERS);
            if (GetProcessMemoryInfo(hCloser.h, &pmc, sizeof(pmc))) {
                auto report = analyzeProcess(e.pid, e.name, pmc.WorkingSetSize, hCloser.h);
                if (report.suspicious) {
                    {
                        std::lock_guard<std::mutex> lock(m_dataMutex);
                        auto it = std::find_if(m_reports.begin(), m_reports.end(),
                            [pid = e.pid](const LeakReport& r) { return r.pid == pid; });
                        if (it != m_reports.end()) {
                            *it = report;
                        } else {
                            m_reports.push_back(report);
                        }
                    }
                    if (report.growthBytes >= m_thresholdMB * 1024 * 1024 || report.privateGrowthBytes >= m_thresholdMB * 1024 * 1024) {
                        Core::EventBus::instance().post(Constants::EventType::LeakDetected);
                        std::string pname(report.processName.begin(), report.processName.end());
                        Logger::instance().warn(std::string("[LeakHunter] Potential leak: ") + pname
                            + " PID:" + std::to_string(report.pid)
                            + " WS growth: " + std::to_string(report.growthBytes / (1024*1024)) + " MB"
                            + " private growth: " + std::to_string(report.privateGrowthBytes / (1024*1024)) + " MB"
                            + " accel: " + std::to_string(report.accelFactor));
                    }
                }
            }
            }
            {
                std::lock_guard<std::mutex> lock(m_dataMutex);
                if (m_reports.size() > 1000) {
                    m_reports.erase(m_reports.begin(), m_reports.begin() + 900);
                }
                auto now = std::chrono::steady_clock::now();
                m_reports.erase(std::remove_if(m_reports.begin(), m_reports.end(),
                    [now](const LeakReport& r) {
                        auto age = std::chrono::duration_cast<std::chrono::minutes>(now - r.detectedAt).count();
                        return age > 60 || (r.growthBytes == 0 && r.privateGrowthBytes == 0);
                    }
                ), m_reports.end());
                for (auto it = m_history.begin(); it != m_history.end();) {
                    if (seenPids.find(it->first) == seenPids.end()) {
                        it = m_history.erase(it);
                    } else {
                        ++it;
                    }
                }
            }
        } catch (const std::exception& e) {
            Logger::instance().error(std::string("[LeakHunter] Error: ") + e.what());
        } catch (...) {
            Logger::instance().error("[LeakHunter] Unknown error");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(Constants::LEAK_CHECK_INTERVAL_MS));
    }
}
std::vector<LeakReport> LeakHunter::currentReports() const {
    std::lock_guard<std::mutex> lock(m_dataMutex);
    std::vector<LeakReport> sorted = m_reports;
    std::sort(sorted.begin(), sorted.end(),
        [](const LeakReport& a, const LeakReport& b) {
            return a.growthBytes > b.growthBytes;
        }
    );
    return sorted;
}
std::vector<LeakReport> LeakHunter::getActiveLeaks(uint64_t minGrowthMB) {
    std::lock_guard<std::mutex> lock(m_dataMutex);
    std::vector<LeakReport> leaks;
    uint64_t minBytes = minGrowthMB * 1024 * 1024;
    for (const auto& [pid, hist] : m_history) {
        if (hist.samples.size() >= static_cast<size_t>(LEAK_MIN_SAMPLES)) {
            uint64_t first = hist.samples.front();
            uint64_t last = hist.samples.back();
            uint64_t privFirst = hist.privateSamples.empty() ? 0 : hist.privateSamples.front();
            uint64_t privLast = hist.privateSamples.empty() ? 0 : hist.privateSamples.back();
            uint64_t wsGrowth = (last > first) ? (last - first) : 0;
            uint64_t privGrowth = (privLast > privFirst) ? (privLast - privFirst) : 0;
            if (wsGrowth >= minBytes || privGrowth >= minBytes) {
                LeakReport r;
                r.pid = pid;
                r.processName = hist.name;
                r.initialWorkingSet = first;
                r.currentWorkingSet = last;
                r.growthBytes = wsGrowth;
                r.privateGrowthBytes = privGrowth;
                r.sampleCount = static_cast<int>(hist.samples.size());
                r.suspicious = true;
                r.privatePeak = hist.maxPrivateUsage;
                leaks.push_back(r);
            }
        }
    }
    std::sort(leaks.begin(), leaks.end(),
        [](const LeakReport& a, const LeakReport& b) {
            return a.growthBytes > b.growthBytes;
        }
    );
    return leaks;
}
void LeakHunter::setThresholdMB(uint64_t mb) {
    m_thresholdMB.store(std::max(uint64_t{10}, std::min(uint64_t{10000}, mb)));
}
void LeakHunter::setEnabled(bool enabled) {    m_enabled.store(enabled);}
bool LeakHunter::isEnabled() const {    return m_enabled.load();}
} // namespace RAMFlux::LeakHunter
