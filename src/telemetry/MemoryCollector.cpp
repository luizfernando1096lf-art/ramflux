// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "MemoryCollector.h"
#include "ntapi/FluxNTAPI.h"
#include "process/ProcessCache.h"
#include <windows.h>
#include <psapi.h>
#include <algorithm>
#include <winternl.h>
namespace RAMFlux::Telemetry {
MemoryCollector::MemoryCollector() {    m_lastCpuTime = std::chrono::steady_clock::now();
}
MemorySnapshot MemoryCollector::collect() {    MemorySnapshot snap{};    snap.timestamp = std::chrono::steady_clock::now();    MEMORYSTATUSEX memStatus;    memStatus.dwLength = sizeof(memStatus);
    if(GlobalMemoryStatusEx(&memStatus)) {        snap.totalRam = memStatus.ullTotalPhys;        snap.usedRam = memStatus.ullTotalPhys - memStatus.ullAvailPhys;        snap.freeRam = memStatus.ullAvailPhys;        snap.memoryLoad = memStatus.dwMemoryLoad;        snap.totalVirtual = memStatus.ullTotalVirtual;        snap.usedVirtual = memStatus.ullTotalVirtual - memStatus.ullAvailVirtual;        snap.totalPageFile = memStatus.ullTotalPageFile;        snap.usedPageFile = memStatus.ullTotalPageFile - memStatus.ullAvailPageFile;    }    PERFORMANCE_INFORMATION perfInfo{};
    perfInfo.cb = sizeof(perfInfo);
    if(GetPerformanceInfo(&perfInfo, sizeof(perfInfo))) {        snap.commitLimit = static_cast<uint64_t>(perfInfo.CommitLimit) * perfInfo.PageSize;        snap.committedMemory = static_cast<uint64_t>(perfInfo.CommitTotal) * perfInfo.PageSize;        snap.cachedMemory = static_cast<uint64_t>(perfInfo.SystemCache) * perfInfo.PageSize;        snap.kernelMemory = static_cast<uint64_t>(perfInfo.KernelTotal) * perfInfo.PageSize;        snap.kernelPaged = static_cast<uint64_t>(perfInfo.KernelPaged) * perfInfo.PageSize;        snap.kernelNonpaged = static_cast<uint64_t>(perfInfo.KernelNonpaged) * perfInfo.PageSize;        snap.processCount = perfInfo.ProcessCount;    }    snap.standbyMemory = NtApi::getStandbyMemorySize();    snap.modifiedMemory = NtApi::getTotalModifiedMemory();    snap.compressedMemory = NtApi::getCompressedMemorySize();    snap.compressionTotalData = NtApi::getCompressionTotalData();
    if(snap.compressionTotalData > snap.compressedMemory && snap.compressedMemory > 0) {        snap.compressionRatio = static_cast<double>(snap.compressionTotalData) / snap.compressedMemory;    }    snap.pressureScore = snap.memoryLoad;    FILETIME idleTime, kernelTime, userTime;
    if(GetSystemTimes(&idleTime, &kernelTime, &userTime)) {
        auto now = std::chrono::steady_clock::now();
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastCpuTime).count();
        uint64_t idle = (static_cast<uint64_t>(idleTime.dwHighDateTime) << 32) | idleTime.dwLowDateTime;
        uint64_t kernel = (static_cast<uint64_t>(kernelTime.dwHighDateTime) << 32) | kernelTime.dwLowDateTime;
        uint64_t user = (static_cast<uint64_t>(userTime.dwHighDateTime) << 32) | userTime.dwLowDateTime;
        if(elapsed > 0 && (m_prevKernelTime > 0 || m_prevUserTime > 0 || m_prevIdleTime > 0)) {
            uint64_t curTotal = kernel + user;
            uint64_t prevTotal = m_prevKernelTime + m_prevUserTime;
            // Guard against counter wrap/reset so unsigned subtraction never underflows.
            if(curTotal >= prevTotal && idle >= m_prevIdleTime) {
                uint64_t totalDiff = curTotal - prevTotal;
                uint64_t idleDiff = idle - m_prevIdleTime;
                if(totalDiff > 0) {
                    double busy = 0.0;
                    if(totalDiff > idleDiff)
                        busy = static_cast<double>(totalDiff - idleDiff) * 100.0 / static_cast<double>(totalDiff);
                    snap.cpuUsage = std::clamp(busy, 0.0, 100.0);
                }
            }
        }
        m_prevIdleTime = idle;
        m_prevKernelTime = kernel;
        m_prevUserTime = user;
        m_lastCpuTime = now;
    }    uint64_t currentPageFileUsage = snap.usedPageFile;
    auto pfNow = std::chrono::steady_clock::now();
    auto pfElapsed = std::chrono::duration_cast<std::chrono::milliseconds>(pfNow - m_lastPFTime).count();
    if(pfElapsed > 0 && m_lastPageFileSample > 0) {        int64_t delta = static_cast<int64_t>(currentPageFileUsage) - static_cast<int64_t>(m_lastPageFileSample);
    if(delta > 0) {            snap.hardFaultsPerSec = static_cast<uint64_t>(delta * 1000 / pfElapsed / 4096);        }
    if(m_prevFaultRate > 0 && snap.hardFaultsPerSec > 0) {            snap.pageFaultTrend = (static_cast<double>(snap.hardFaultsPerSec) - m_prevFaultRate) / m_prevFaultRate;        }        m_prevFaultRate = snap.hardFaultsPerSec;    }    m_lastPageFileSample = currentPageFileUsage;    m_lastPFTime = pfNow;
    // Keep the fractional part: a healthy queue is 0.x, so integer truncation
    // made every "disk is busy" heuristic (e.g. > 2) permanently false.
    snap.diskQueueLength = NtApi::getDiskQueueLength();
    auto numa = NtApi::getNumaInfo();
    snap.numaNodeCount = numa.highestNode + 1;
    snap.numaAvailableMemory = std::move(numa.availableMemoryPerNode);
    collectProcesses(snap);
    return snap;
}

double MemoryCollector::computeProcessCpuPercent(uint32_t pid) {
    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!hProcess) return 0.0;
    FILETIME create{}, exit{}, kernel{}, user{};
    if(!GetProcessTimes(hProcess, &create, &exit, &kernel, &user)) {
        CloseHandle(hProcess);
        return 0.0;
    }
    CloseHandle(hProcess);
    auto now = std::chrono::steady_clock::now();
    uint64_t kt = (static_cast<uint64_t>(kernel.dwHighDateTime) << 32) | kernel.dwLowDateTime;
    uint64_t ut = (static_cast<uint64_t>(user.dwHighDateTime) << 32) | user.dwLowDateTime;
    auto it = m_processCpuHistory.find(pid);
    double cpuPct = 0.0;
    if(it != m_processCpuHistory.end()) {
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - it->second.sampleTime).count();
        if(elapsed > 0) {
            uint64_t curTotal = kt + ut;
            uint64_t prevTotal = it->second.kernelTime + it->second.userTime;
            if(curTotal >= prevTotal) {
                uint64_t totalDelta = curTotal - prevTotal;
                cpuPct = (static_cast<double>(totalDelta) / 10000.0) / static_cast<double>(elapsed) * 100.0;
                if(cpuPct < 0.0) cpuPct = 0.0;
                if(cpuPct > 100.0) cpuPct = 100.0;
            }
        }
    }
    m_processCpuHistory[pid] = {kt, ut, now};
    return (std::min)(cpuPct, 100.0);
}

void MemoryCollector::collectProcesses(MemorySnapshot& snap) {
    if(++m_processScanCounter < 3) {
        snap.topProcesses = m_cachedTopProcesses;
        return;
    }
    m_processScanCounter = 0;
    Process::ProcessCache::instance().update();
    auto entries = Process::ProcessCache::instance().processes();
    std::vector<ProcessMemoryBreakdown> processes;
    for(const auto& e : entries) {
        ProcessMemoryBreakdown pi;
        pi.pid = e.pid;
        pi.name = e.name;
        pi.workingSet = e.workingSet;
        pi.peakWorkingSet = e.peakWorkingSet;
        pi.privateUsage = e.privateUsage;
        pi.pageFileUsage = e.pageFileUsage;
        pi.pageFaults = e.pageFaults;
        pi.standbyMemory = NtApi::getProcessStandbyMemory(e.pid);
        pi.threadCount = e.threadCount;
        pi.cpuPercent = computeProcessCpuPercent(e.pid);
        pi.coldPageBytes = e.coldPageBytes;
        SYSTEM_INFO coldSi; GetSystemInfo(&coldSi);
        pi.coldPageRatio = (e.totalSnapshotPages > 0)
            ? static_cast<double>(e.coldPageBytes) / (e.totalSnapshotPages * coldSi.dwPageSize) : 0.0;
        processes.push_back(pi);
    }
    std::sort(processes.begin(), processes.end(),
        [](const ProcessMemoryBreakdown& a, const ProcessMemoryBreakdown& b) {
            return a.workingSet > b.workingSet;
        });
    if(processes.size() > 20) processes.resize(20);
    if(m_processCpuHistory.size() > 500) {
        std::unordered_map<uint32_t, ProcessCpuSample> active;
        for(const auto& p : processes) {
            auto it = m_processCpuHistory.find(p.pid);
            if(it != m_processCpuHistory.end())
                active[p.pid] = it->second;
        }
        m_processCpuHistory = std::move(active);
    }
    m_cachedTopProcesses = processes;
    snap.topProcesses = processes;
}} // namespace RAMFlux::Telemetry 