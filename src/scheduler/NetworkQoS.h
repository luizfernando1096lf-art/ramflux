// SPDX-License-Identifier: MIT
// Copyright (C) 2025 RAMFlux Technologies
#pragma once
#include <atomic>
#include <chrono>
#include <mutex>
#include <unordered_map>
#include <cstdint>
#include <windows.h>
namespace RAMFlux::Scheduler {
class NetworkQoS {
public:
    NetworkQoS();
    ~NetworkQoS();
    void setEnabled(bool enabled);
    bool isEnabled() const;
    void update(DWORD gamePid, bool gameRunning);
    void reset();
    int prioritizedCount() const;
    std::vector<uint32_t> prioritizedPids() const;
private:
    void applyPriority(uint32_t pid, uint32_t priority);
    void removePriority(uint32_t pid);
    std::atomic<bool> m_enabled{false};
    mutable std::mutex m_mutex;
    std::unordered_map<uint32_t, uint32_t> m_prioritized; // pid -> priority
    std::chrono::steady_clock::time_point m_lastUpdate;
    uint32_t m_selfPid{0};
    static constexpr int UPDATE_INTERVAL_MS = 15000;
};
} // namespace RAMFlux::Scheduler