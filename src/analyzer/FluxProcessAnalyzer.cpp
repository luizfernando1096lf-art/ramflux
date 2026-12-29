// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "FluxProcessAnalyzer.h"
#include <windows.h>
#include <psapi.h>
#include <algorithm>
#include "core/Logger.h"
#include "process/ProcessCache.h"
#include <chrono>
#include <unordered_set>
namespace RAMFlux::Analyzer {
using RAMFlux::Core::Logger;
bool FluxProcessAnalyzer::initialize() {    Logger::instance().info("[FluxProcessAnalyzer] Initializing...");    m_initialized = true;
    return true;
}
void FluxProcessAnalyzer::shutdown() {    m_initialized.store(false);
    {
        std::lock_guard<std::mutex> lock(m_cpuMutex);
        m_cpuSamples.clear();
    }
    Logger::instance().info("[FluxProcessAnalyzer] Shutdown complete");
}
std::string FluxProcessAnalyzer::name() const {
return "FluxProcessAnalyzer";
}
uint64_t FluxProcessAnalyzer::calculateCpuUsage(uint32_t pid) {    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!hProcess)
return 0;    FILETIME createTime, exitTime, kernelTime, userTime;
    if(!GetProcessTimes(hProcess, &createTime, &exitTime, &kernelTime, &userTime)) {        CloseHandle(hProcess);
    return 0;    }    CloseHandle(hProcess);
uint64_t kernel = (static_cast<uint64_t>(kernelTime.dwHighDateTime) << 32) | kernelTime.dwLowDateTime;
uint64_t user = (static_cast<uint64_t>(userTime.dwHighDateTime) << 32) | userTime.dwLowDateTime;
    auto now = std::chrono::steady_clock::now();
uint64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(        now.time_since_epoch()).count();
    std::lock_guard<std::mutex> lock(m_cpuMutex);
    if(m_cpuSamples.size() > 4096) {
        auto entries = Process::ProcessCache::instance().processes();
        std::unordered_set<uint32_t> live(entries.size() * 2);
        for(const auto& e : entries) live.insert(e.pid);
        for(auto it2 = m_cpuSamples.begin(); it2 != m_cpuSamples.end(); ) {
            if(live.find(it2->first) == live.end()) it2 = m_cpuSamples.erase(it2);
            else ++it2;
        }
    }
    auto it = m_cpuSamples.find(pid);
    if(it == m_cpuSamples.end()) {        m_cpuSamples[pid] = {
kernel, user, nowMs};
return 0;    }    int64_t kernelDelta = static_cast<int64_t>(kernel - it->second.kernel);
int64_t userDelta = static_cast<int64_t>(user - it->second.user);
uint64_t timeDelta = nowMs - it->second.time;
int64_t totalDelta = kernelDelta + userDelta;
    it->second = {kernel, user, nowMs};
if(timeDelta == 0 || totalDelta < 0)
return 0;
    return totalDelta * 100 / (static_cast<int64_t>(timeDelta) * 10000);
}
ProcessInfo FluxProcessAnalyzer::getProcessInfo(uint32_t pid) {    ProcessInfo info;    info.pid = pid;
HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if(hProcess) {        PROCESS_MEMORY_COUNTERS_EX pmc;
        pmc.cb = sizeof(pmc);
    if(GetProcessMemoryInfo(hProcess, reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&pmc), sizeof(pmc))) {            info.workingSet = pmc.WorkingSetSize;            info.peakWorkingSet = pmc.PeakWorkingSetSize;            info.pageFaults = pmc.PageFaultCount;            info.privateUsage = pmc.PrivateUsage;            info.pageFileUsage = pmc.PagefileUsage;        }        info.handleCount = 0;        info.threadCount = 0;        CloseHandle(hProcess);    }    info.cpuPercent = static_cast<double>(calculateCpuUsage(pid));
    return info;
}
std::vector<ProcessInfo> FluxProcessAnalyzer::getTopProcesses(int count) {    std::vector<ProcessInfo> processes;
    auto entries = Process::ProcessCache::instance().processes();
    for(const auto& e : entries) {
        ProcessInfo info;
        info.pid = e.pid;
        info.name = e.name;
        info.workingSet = e.workingSet;
        info.peakWorkingSet = e.peakWorkingSet;
        info.pageFaults = e.pageFaults;
        info.privateUsage = e.privateUsage;
        info.pageFileUsage = e.pageFileUsage;
        info.threadCount = e.threadCount;
        info.handleCount = 0;
        info.cpuPercent = static_cast<double>(calculateCpuUsage(e.pid));
        processes.push_back(info);
    }
    std::sort(processes.begin(), processes.end(),
        [](const ProcessInfo& a, const ProcessInfo& b) {
            return a.workingSet > b.workingSet;
        });
    if(static_cast<int>(processes.size()) > count) processes.resize(count);
    return processes;
}
std::vector<ProcessInfo> FluxProcessAnalyzer::detectMemoryLeaks(uint64_t thresholdMB) {    auto processes = getTopProcesses(50);
std::vector<ProcessInfo> leaks;
uint64_t thresholdBytes = thresholdMB * 1024 * 1024;
    for(const auto& p : processes) {
if(p.workingSet > thresholdBytes) {            leaks.push_back(p);        }    }
return leaks;
}
bool FluxProcessAnalyzer::trimProcess(uint32_t pid) {    HANDLE hProcess = OpenProcess(PROCESS_SET_QUOTA | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if(!hProcess)
return false;
BOOL result = SetProcessWorkingSetSize(hProcess, (SIZE_T)-1, (SIZE_T)-1);    CloseHandle(hProcess);
    return result != FALSE;
}} // namespace RAMFlux::Analyzer


