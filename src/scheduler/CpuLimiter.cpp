// SPDX-License-Identifier: MIT
// Copyright (C) 2025 RAMFlux Technologies
#include "CpuLimiter.h"
#include "core/Logger.h"
#include "ntapi/FluxNTAPI.h"
#include "process/ProcessCache.h"
#include <algorithm>
#include <psapi.h>
namespace RAMFlux::Scheduler {
using RAMFlux::Core::Logger;
CpuLimiter::CpuLimiter() {
    m_selfPid = GetCurrentProcessId();
    m_lastUpdate = std::chrono::steady_clock::now();
}
CpuLimiter::~CpuLimiter() { reset(); }
void CpuLimiter::setEnabled(bool enabled) {
    m_enabled.store(enabled);
    if(!enabled) reset();
    Logger::instance().info(std::string("[CpuLimiter] ") + (enabled ? "enabled" : "disabled"));
}
bool CpuLimiter::isEnabled() const { return m_enabled.load(); }
void CpuLimiter::setLimitPercent(uint32_t percent) {
    m_limitPercent.store(std::clamp(percent, 1u, 100u));
}
uint32_t CpuLimiter::limitPercent() const { return m_limitPercent.load(); }
void CpuLimiter::setProcessThresholdMB(uint64_t mb) { m_processThresholdMB.store(mb); }
uint64_t CpuLimiter::processThresholdMB() const { return m_processThresholdMB.load(); }
void CpuLimiter::setSystemCpuThreshold(double percent) {
    m_systemCpuThreshold.store(std::clamp(percent, 0.0, 100.0));
}
double CpuLimiter::systemCpuThreshold() const { return m_systemCpuThreshold.load(); }
int CpuLimiter::limitedProcessCount() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return static_cast<int>(m_jobHandles.size());
}
std::vector<uint32_t> CpuLimiter::limitedPids() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<uint32_t> pids;
    pids.reserve(m_jobHandles.size());
    for(const auto& [pid, _] : m_jobHandles) pids.push_back(pid);
    return pids;
}
bool CpuLimiter::shouldLimit(const std::wstring& name, uint64_t workingSetBytes, uint32_t pid) const {
    if(pid == m_selfPid || pid <= 4) return false;
    if(workingSetBytes < m_processThresholdMB.load() * 1024ULL * 1024ULL) return false;
    std::wstring exeName = name;
    for(auto& c : exeName) c = towlower(c);
    if(exeName.find(L"ramflux") != std::wstring::npos) return false;
    if(exeName.find(L"svchost") != std::wstring::npos) return false;
    if(exeName.find(L"system") != std::wstring::npos) return false;
    if(exeName.find(L"csrss") != std::wstring::npos) return false;
    if(exeName.find(L"winlogon") != std::wstring::npos) return false;
    if(exeName.find(L"services") != std::wstring::npos) return false;
    return true;
}
void CpuLimiter::applyLimit(uint32_t pid) {
    HANDLE hJob = NtApi::createCpuLimitJob(m_limitPercent.load());
    if(!hJob) {
        Logger::instance().debug(std::string("[CpuLimiter] Failed to create job for PID ") + std::to_string(pid));
        return;
    }
    if(!NtApi::assignProcessToJob(hJob, pid)) {
        CloseHandle(hJob);
        Logger::instance().debug(std::string("[CpuLimiter] Failed to assign PID ") + std::to_string(pid) + " to job");
        return;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_jobHandles.find(pid);
    if(it != m_jobHandles.end()) CloseHandle(it->second);
    m_jobHandles[pid] = hJob;
    Logger::instance().info(std::string("[CpuLimiter] Limited PID ") + std::to_string(pid) + " to " + std::to_string(m_limitPercent.load()) + "% CPU");
}
void CpuLimiter::removeLimit(uint32_t pid) {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_jobHandles.find(pid);
    if(it == m_jobHandles.end()) return;
    CloseHandle(it->second);
    m_jobHandles.erase(it);
    Logger::instance().debug(std::string("[CpuLimiter] Removed limit for PID ") + std::to_string(pid));
}
void CpuLimiter::cleanupZombies() {
    std::vector<uint32_t> zombies;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        for(const auto& [pid, _] : m_jobHandles) {
            if(!NtApi::isProcessRunning(pid)) zombies.push_back(pid);
        }
    }
    for(uint32_t pid : zombies) removeLimit(pid);
}
void CpuLimiter::update() {
    if(!m_enabled.load()) return;
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastUpdate).count();
    if(elapsed < UPDATE_INTERVAL_MS) return;
    m_lastUpdate = now;
    FILETIME idle, kernel, user;
    if(!GetSystemTimes(&idle, &kernel, &user)) return;
    auto idleT = static_cast<uint64_t>(idle.dwHighDateTime) << 32 | idle.dwLowDateTime;
    auto kernelT = static_cast<uint64_t>(kernel.dwHighDateTime) << 32 | kernel.dwLowDateTime;
    auto userT = static_cast<uint64_t>(user.dwHighDateTime) << 32 | user.dwLowDateTime;
    uint64_t totalTime = kernelT + userT;
    if(m_resetCpuStats) {
        m_prevTotal = totalTime; m_prevIdle = idleT;
        m_resetCpuStats = false;
        return;
    }
    double cpuLoad = 0.0;
    if(m_prevTotal > 0 && totalTime > m_prevTotal) {
        uint64_t deltaTotal = totalTime - m_prevTotal;
        uint64_t deltaIdle = idleT - m_prevIdle;
        if(deltaIdle > deltaTotal) deltaIdle = deltaTotal;
        cpuLoad = (1.0 - static_cast<double>(deltaIdle) / deltaTotal) * 100.0;
    }
    m_prevTotal = totalTime;
    m_prevIdle = idleT;
    if(cpuLoad < m_systemCpuThreshold.load()) {
        bool hadLimits = false;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            hadLimits = !m_jobHandles.empty();
        }
        if(hadLimits) {
            Logger::instance().info(std::string("[CpuLimiter] CPU load ") + std::to_string(static_cast<int>(cpuLoad))
                + "% below threshold " + std::to_string(static_cast<int>(m_systemCpuThreshold.load()))
                + "%, removing all limits");
            reset();
        }
        return;
    }
    cleanupZombies();
    auto entries = Process::ProcessCache::instance().processes();
    std::vector<uint32_t> candidates;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        for(const auto& e : entries) {
            if(e.pid == m_selfPid || e.pid <= 4) continue;
            if(m_jobHandles.find(e.pid) != m_jobHandles.end()) continue;
            if(!shouldLimit(e.name, e.workingSet, e.pid)) continue;
            candidates.push_back(e.pid);
        }
    }
    for(uint32_t pid : candidates) applyLimit(pid);
}
void CpuLimiter::reset() {
    std::lock_guard<std::mutex> lock(m_mutex);
    for(auto& [pid, hJob] : m_jobHandles) {
        CloseHandle(hJob);
        Logger::instance().debug(std::string("[CpuLimiter] Closed job for PID ") + std::to_string(pid));
    }
    m_jobHandles.clear();
    m_resetCpuStats = true;
}
} // namespace RAMFlux::Scheduler