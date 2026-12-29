// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>
#include <chrono>
#include <mutex>
namespace RAMFlux::Process {
struct ProcessEntry {
    uint32_t pid{0};
    std::wstring name;
    uint32_t sessionId{0};
    uint32_t threadCount{0};
    uint64_t workingSet{0};
    uint64_t privateUsage{0};
    uint64_t peakWorkingSet{0};
    uint64_t pageFileUsage{0};
    uint64_t pageFaults{0};
    uint64_t wsDelta{0};
    uint64_t prevWorkingSet{0};
    uint64_t coldPageBytes{0};
    uint64_t totalSnapshotPages{0};
    std::chrono::steady_clock::time_point lastWsChangeTime;
    std::vector<uint64_t> wsSnapshot;
};
struct SessionInfo {    uint32_t sessionId{0};
std::vector<ProcessEntry> processes;
uint64_t totalMemory{0}; };
class ProcessCache {
public:
    static ProcessCache& instance();
    void update();
    void refreshAll();
    std::vector<ProcessEntry> processes() const;
    std::vector<SessionInfo> sessions() const;
    int processCount() const;
    bool findByName(const std::wstring& name, ProcessEntry& out) const;
    uint64_t getWorkingSet(uint32_t pid) const;
private:
    ProcessCache() = default;
    mutable std::mutex m_mutex;
    std::vector<ProcessEntry> m_entries;
    std::vector<SessionInfo> m_sessions;
    std::atomic<int> m_detailCounter{0};
    static constexpr int DETAIL_INTERVAL = 3;
    void loadDetails(std::vector<ProcessEntry>& entries);
    void rebuildSessions();
};
} // namespace RAMFlux::Process
