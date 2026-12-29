// SPDX-License-Identifier: MIT
// Copyright (C) 2025 RAMFlux Technologies
#pragma once
#include <atomic>
#include <chrono>
#include <mutex>
#include <unordered_map>
#include <vector>
#include <cstdint>
#include <string>
#include "ntapi/FluxNTAPI.h"
namespace RAMFlux::Scheduler {
struct IoProcessEntry {
    uint32_t pid{0};
    std::wstring name;
    uint64_t readRateBps{0};
    uint64_t writeRateBps{0};
    uint64_t totalRead{0};
    uint64_t totalWrite{0};
};
class IoMonitor {
public:
    IoMonitor();
    void setEnabled(bool enabled);
    bool isEnabled() const;
    void update();
    void reset();
    std::vector<IoProcessEntry> topReaders(int count = 10) const;
    std::vector<IoProcessEntry> topWriters(int count = 10) const;
    NtApi::SystemIoRates systemStats() const;
private:
    std::atomic<bool> m_enabled{false};
    mutable std::mutex m_mutex;
    std::unordered_map<uint32_t, NtApi::ProcessIoRates> m_prevSnapshot;
    std::chrono::steady_clock::time_point m_lastUpdate;
    std::vector<IoProcessEntry> m_entries;
    NtApi::SystemIoRates m_systemStats{};
    uint32_t m_selfPid{0};
    static constexpr int UPDATE_INTERVAL_MS = 2000;
};
} // namespace RAMFlux::Scheduler