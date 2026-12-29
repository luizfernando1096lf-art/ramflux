// SPDX-License-Identifier: MIT
// Copyright (C) 2025 RAMFlux Technologies
#include "NetworkQoS.h"
#include "core/Logger.h"
#include "ntapi/FluxNTAPI.h"
#include "process/ProcessCache.h"
#include <algorithm>
namespace RAMFlux::Scheduler {
using RAMFlux::Core::Logger;
NetworkQoS::NetworkQoS() {
    m_selfPid = GetCurrentProcessId();
    m_lastUpdate = std::chrono::steady_clock::now();
}
NetworkQoS::~NetworkQoS() { reset(); }
void NetworkQoS::setEnabled(bool enabled) {
    m_enabled.store(enabled);
    if(!enabled) reset();
    Logger::instance().info(std::string("[NetworkQoS] ") + (enabled ? "enabled" : "disabled"));
}
bool NetworkQoS::isEnabled() const { return m_enabled.load(); }
int NetworkQoS::prioritizedCount() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return static_cast<int>(m_prioritized.size());
}
std::vector<uint32_t> NetworkQoS::prioritizedPids() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<uint32_t> pids;
    pids.reserve(m_prioritized.size());
    for(const auto& [pid, _] : m_prioritized) pids.push_back(pid);
    return pids;
}
void NetworkQoS::applyPriority(uint32_t pid, uint32_t priority) {
    if(NtApi::setProcessNetworkPriority(pid, priority)) {
        m_prioritized[pid] = priority;
        Logger::instance().debug(std::string("[NetworkQoS] Set PID ") + std::to_string(pid)
            + " network priority to " + std::to_string(priority));
    }
}
void NetworkQoS::removePriority(uint32_t pid) {
    auto it = m_prioritized.find(pid);
    if(it == m_prioritized.end()) return;
    NtApi::setProcessNetworkPriority(pid, NtApi::NET_PRIORITY_NORMAL);
    m_prioritized.erase(it);
    Logger::instance().debug(std::string("[NetworkQoS] Reset PID ") + std::to_string(pid));
}
void NetworkQoS::update(DWORD gamePid, bool gameRunning) {
    if(!m_enabled.load()) return;
    auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(m_mutex);
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastUpdate).count();
    if(elapsed < UPDATE_INTERVAL_MS) return;
    m_lastUpdate = now;
    auto entries = Process::ProcessCache::instance().processes();
    std::unordered_map<uint32_t, bool> stillActive;
    if(gameRunning && gamePid > 0) {
        applyPriority(gamePid, NtApi::NET_PRIORITY_HIGH);
        stillActive[gamePid] = true;
    }
    auto netStats = NtApi::getProcessNetStats();
    for(const auto& ns : netStats) {
        if(ns.pid == m_selfPid || ns.pid <= 4 || ns.pid == gamePid) continue;
        uint32_t totalConns = ns.tcpConnections + ns.udpConnections;
        if(totalConns == 0) continue;
        bool isKnownBackground = false;
        for(const auto& e : entries) {
            if(e.pid != ns.pid) continue;
            std::wstring exe = e.name;
            for(auto& c : exe) c = towlower(c);
            if(exe.find(L"svchost") != std::wstring::npos ||
               exe.find(L"system") != std::wstring::npos ||
               exe.find(L"services") != std::wstring::npos ||
               exe.find(L"lsass") != std::wstring::npos ||
               exe.find(L"spoolsv") != std::wstring::npos) {
                isKnownBackground = true;
            }
            break;
        }
        if(isKnownBackground) continue;
        if(ns.udpConnections > 30 || totalConns > 100) {
            uint32_t priority = (totalConns > 200)
                ? NtApi::NET_PRIORITY_VERY_LOW
                : NtApi::NET_PRIORITY_LOW;
            applyPriority(ns.pid, priority);
            stillActive[ns.pid] = true;
        }
    }
    std::vector<uint32_t> toRemove;
    for(const auto& [pid, prio] : m_prioritized) {
        if(pid == gamePid) continue;
        if(stillActive.find(pid) == stillActive.end()) toRemove.push_back(pid);
    }
    for(uint32_t pid : toRemove) removePriority(pid);
}
void NetworkQoS::reset() {
    std::lock_guard<std::mutex> lock(m_mutex);
    for(const auto& [pid, _] : m_prioritized) {
        NtApi::setProcessNetworkPriority(pid, NtApi::NET_PRIORITY_NORMAL);
    }
    m_prioritized.clear();
}
} // namespace RAMFlux::Scheduler