// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
namespace RAMFlux::AI {
struct ProcessStandbyEntry {
    uint32_t pid{0};
    std::wstring name;
    uint64_t standbyBytes{0};
    uint64_t workingSet{0};
    int sampleCount{0};
    double confidence{0.0};
};
struct StandbyReport {
    std::vector<ProcessStandbyEntry> topProcesses;
    uint64_t totalTrackedBytes{0};
    int trackedProcesses{0};
    int totalSamples{0};
    bool hasRealData{false};
};
class StandbyScanner {
public:
    StandbyScanner();
    void refresh();
    uint64_t standbyBytes(uint32_t pid) const;
    std::unordered_map<uint32_t, uint64_t> allStandbyBytes() const;
    std::vector<ProcessStandbyEntry> topStandby(size_t n = 10) const;
    StandbyReport report() const;
    void reset();
    void setEnabled(bool enabled);
    bool isEnabled() const;
    static constexpr uint64_t MIN_CLEAN_DELTA{256ULL * 1024 * 1024};
    static constexpr int REFRESH_INTERVAL_SEC{30};
private:
    struct WsSample {
        std::chrono::steady_clock::time_point time;
        uint64_t standbyTotal{0};
        std::unordered_map<uint32_t, uint64_t> pageFaults;
        std::unordered_map<uint32_t, uint64_t> workingSet;
    };
    void takeSample(WsSample& sample) const;
    void distributeClean(const WsSample& before, const WsSample& after);
    std::unordered_map<uint32_t, uint64_t> unlockedAllBytes() const;
    std::vector<ProcessStandbyEntry> topStandbyUnlocked(size_t n = 10) const;
    std::unordered_map<uint32_t, ProcessStandbyEntry> m_entries;
    mutable std::mutex m_mtx;
    std::atomic<bool> m_enabled{true};
    WsSample m_pendingBefore;
    bool m_hasPendingBefore{false};
    std::chrono::steady_clock::time_point m_lastRefresh;
    int m_totalSamples{0};
};
} // namespace RAMFlux::AI
