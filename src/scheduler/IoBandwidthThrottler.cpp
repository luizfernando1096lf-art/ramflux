// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "IoBandwidthThrottler.h"
#include "core/Logger.h"
#include "ntapi/FluxNTAPI.h"
#include "process/ProcessCache.h"
#include <algorithm>
namespace RAMFlux::Scheduler {
using Core::Logger;
IoBandwidthThrottler::IoBandwidthThrottler() {
    m_selfPid = GetCurrentProcessId();
    m_lastUpdate = std::chrono::steady_clock::now();
}
IoBandwidthThrottler::~IoBandwidthThrottler() { reset(); }
void IoBandwidthThrottler::setEnabled(bool enabled) {
    m_enabled.store(enabled);
    if(!enabled) reset();
    Logger::instance().info(std::string("[IoBandwidth] ") + (enabled ? "enabled" : "disabled"));
}
bool IoBandwidthThrottler::isEnabled() const { return m_enabled.load(); }
void IoBandwidthThrottler::setDiskQueueThreshold(double threshold) {
    m_diskQueueThreshold.store(std::max(0.5, threshold));
}
double IoBandwidthThrottler::diskQueueThreshold() const { return m_diskQueueThreshold.load(); }
void IoBandwidthThrottler::setIoPriorityLevel(int level) {
    m_ioPriority.store(std::clamp(level, 0, 1));
}
int IoBandwidthThrottler::ioPriorityLevel() const { return m_ioPriority.load(); }
int IoBandwidthThrottler::throttledProcessCount() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return static_cast<int>(m_throttled.size());
}
bool IoBandwidthThrottler::shouldThrottle(const std::wstring& name, uint64_t workingSetBytes, uint32_t pid) const {
    if(pid == m_selfPid || pid <= 4) return false;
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
void IoBandwidthThrottler::applyThrottle(uint32_t pid, int originalPriority) {
    if(!NtApi::setProcessIoPriority(pid, static_cast<uint32_t>(m_ioPriority.load()))) {
        Logger::instance().debug(std::string("[IoBandwidth] Failed to set IO priority for PID ") + std::to_string(pid));
        return;
    }
    m_throttled[pid] = originalPriority;
    Logger::instance().info(std::string("[IoBandwidth] Throttled PID ") + std::to_string(pid)
        + " IO priority -> " + std::to_string(m_ioPriority.load()));
}
void IoBandwidthThrottler::removeThrottle(uint32_t pid) {
    auto it = m_throttled.find(pid);
    if(it == m_throttled.end()) return;
    NtApi::setProcessIoPriority(pid, static_cast<uint32_t>(it->second));
    m_throttled.erase(it);
    Logger::instance().debug(std::string("[IoBandwidth] Restored IO priority for PID ") + std::to_string(pid));
}
void IoBandwidthThrottler::update() {
    if(!m_enabled.load()) return;
    // Serialize update() against reset()/setEnabled(false) so a throttle cannot
    // be applied after reset has already restored all tracked processes.
    std::lock_guard<std::mutex> updateLock(m_updateMutex);
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastUpdate).count();
    if(elapsed < UPDATE_INTERVAL_MS) return;
    m_lastUpdate = now;
    double diskQueue = NtApi::getDiskQueueLength();
    bool underPressure = (diskQueue >= m_diskQueueThreshold.load());
    if(!underPressure) {
        std::unordered_map<uint32_t,int> toRestore;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if(!m_wasUnderPressure) return;
            if(m_pressureDropped.time_since_epoch().count() == 0)
                m_pressureDropped = now;
            auto cooldown = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_pressureDropped).count();
            if(cooldown < COOLDOWN_MS) return;
            if(m_throttled.empty()) {
                m_wasUnderPressure = false;
                m_pressureDropped = {};
                return;
            }
            Logger::instance().info(std::string("[IoBandwidth] Disk queue normalized (")
                + std::to_string(diskQueue) + "), removing all throttles");
            toRestore = m_throttled;
            m_throttled.clear();
            m_wasUnderPressure = false;
            m_pressureDropped = {};
        }
        for(auto& [pid, original] : toRestore)
            NtApi::setProcessIoPriority(pid, static_cast<uint32_t>(original));
        return;
    }
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_wasUnderPressure = true;
        m_pressureDropped = {};
    }
    auto entries = Process::ProcessCache::instance().processes();
    std::vector<std::pair<uint32_t,int>> candidates;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        for(const auto& e : entries) {
            if(m_throttled.find(e.pid) != m_throttled.end()) continue;
            if(!shouldThrottle(e.name, e.workingSet, e.pid)) continue;
            candidates.emplace_back(e.pid, 0);
        }
    }
    for(auto& [pid, dummy] : candidates) {
        int originalPriority = NtApi::getProcessIoPriority(pid);
        if(originalPriority < 0) continue;
        bool throttled = false;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if(!m_enabled.load()) return;
            if(m_throttled.find(pid) != m_throttled.end()) continue;
            if(!NtApi::setProcessIoPriority(pid, static_cast<uint32_t>(m_ioPriority.load()))) continue;
            m_throttled[pid] = originalPriority;
            throttled = true;
        }
        if(throttled) {
            Logger::instance().info(std::string("[IoBandwidth] Throttled PID ") + std::to_string(pid)
                + " IO priority -> " + std::to_string(m_ioPriority.load()));
        }
    }
}
void IoBandwidthThrottler::reset() {
    std::lock_guard<std::mutex> updateLock(m_updateMutex);
    std::unordered_map<uint32_t,int> toRestore;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        toRestore = m_throttled;
        m_throttled.clear();
        m_wasUnderPressure = false;
        m_pressureDropped = {};
    }
    for(auto& [pid, originalPriority] : toRestore)
        NtApi::setProcessIoPriority(pid, static_cast<uint32_t>(originalPriority));
}
} // namespace RAMFlux::Scheduler
