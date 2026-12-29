// SPDX-License-Identifier: MIT
// Copyright (C) 2025 RAMFlux Technologies
#include "IoMonitor.h"
#include "core/Logger.h"
#include "process/ProcessCache.h"
#include <algorithm>
namespace RAMFlux::Scheduler {
using RAMFlux::Core::Logger;
IoMonitor::IoMonitor() {
    m_selfPid = GetCurrentProcessId();
    m_lastUpdate = std::chrono::steady_clock::now();
}
void IoMonitor::setEnabled(bool enabled) {
    m_enabled.store(enabled);
    if(!enabled) reset();
    Logger::instance().info(std::string("[IoMonitor] ") + (enabled ? "enabled" : "disabled"));
}
bool IoMonitor::isEnabled() const { return m_enabled.load(); }
void IoMonitor::update() {
    if(!m_enabled.load()) return;
    auto now = std::chrono::steady_clock::now();
    double secs = std::chrono::duration<double>(now - m_lastUpdate).count();
    if(secs < 1.0) return;
    m_lastUpdate = now;
    auto current = NtApi::getProcessIoRates();
    auto sys = NtApi::getSystemIoRates();
    std::unordered_map<uint32_t, NtApi::ProcessIoRates> currentMap;
    for(auto& s : current) currentMap[s.pid] = s;
    std::lock_guard<std::mutex> lock(m_mutex);
    m_systemStats = std::move(sys);
    m_entries.clear();
    for(const auto& [pid, cur] : currentMap) {
        auto it = m_prevSnapshot.find(pid);
        IoProcessEntry entry;
        entry.pid = cur.pid;
        entry.name = cur.name;
        entry.totalRead = cur.totalRead;
        entry.totalWrite = cur.totalWrite;
        if(it != m_prevSnapshot.end() && secs > 0) {
            uint64_t dRead = (cur.totalRead > it->second.totalRead)
                ? (cur.totalRead - it->second.totalRead) : 0;
            uint64_t dWrite = (cur.totalWrite > it->second.totalWrite)
                ? (cur.totalWrite - it->second.totalWrite) : 0;
            entry.readRateBps = static_cast<uint64_t>(dRead / secs);
            entry.writeRateBps = static_cast<uint64_t>(dWrite / secs);
        }
        if(entry.readRateBps > 0 || entry.writeRateBps > 0)
            m_entries.push_back(entry);
    }
    m_prevSnapshot = std::move(currentMap);
}
void IoMonitor::reset() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_entries.clear();
    m_prevSnapshot.clear();
}
std::vector<IoProcessEntry> IoMonitor::topReaders(int count) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto sorted = m_entries;
    std::partial_sort(sorted.begin(),
        sorted.begin() + std::min<size_t>(count, sorted.size()),
        sorted.end(),
        [](const IoProcessEntry& a, const IoProcessEntry& b) {
            return a.readRateBps > b.readRateBps;
        });
    if(static_cast<size_t>(count) < sorted.size())
        sorted.resize(count);
    return sorted;
}
std::vector<IoProcessEntry> IoMonitor::topWriters(int count) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto sorted = m_entries;
    std::partial_sort(sorted.begin(),
        sorted.begin() + std::min<size_t>(count, sorted.size()),
        sorted.end(),
        [](const IoProcessEntry& a, const IoProcessEntry& b) {
            return a.writeRateBps > b.writeRateBps;
        });
    if(static_cast<size_t>(count) < sorted.size())
        sorted.resize(count);
    return sorted;
}
NtApi::SystemIoRates IoMonitor::systemStats() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_systemStats;
}
} // namespace RAMFlux::Scheduler