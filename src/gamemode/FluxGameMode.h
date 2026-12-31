// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <windows.h>
#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include <unordered_map>
#include <chrono>
#include <deque>
#include <mutex>
#include "core/IModule.h"
namespace RAMFlux::GameMode {
struct ProcessState {
    int originalPagePriority{5};
    uint32_t originalProcessPriority{NORMAL_PRIORITY_CLASS};
    uint32_t originalIoPriority{1};
    bool pagePrioritySaved{false};
    bool processPrioritySaved{false};
    bool ioPrioritySaved{false};
    std::wstring processName;
};
struct GameProfile {
    std::wstring executable;
    std::wstring displayName;
    uint64_t minVRAM{0};
    uint64_t recommendedRAM{0};
    bool competitive{false};
    int cpuPriority{ABOVE_NORMAL_PRIORITY_CLASS};
    int ioPriority{2};
    int pagePriority{5};
    bool disableProBalance{false};
    bool disableWsTrim{false};
    bool disableCompressionTuning{false};
};
struct VramSample {
    std::chrono::steady_clock::time_point time;
    uint64_t usage{0};
    uint64_t budget{0};
    double pressure{0.0};
};
class FluxGameMode : public Core::IModule {
public:
    FluxGameMode();
    ~FluxGameMode() override;
    bool initialize() override;
    void shutdown() override;
    std::string name() const override;
    bool isGameRunning() const;
    std::wstring currentGameName() const;
    DWORD currentGamePid() const;
    void setGameModeEnabled(bool enabled);
    bool isGameModeEnabled() const;
    void setGameOptimizationsEnabled(bool enabled);
    bool isGameOptimizationsEnabled() const;
    uint64_t vramUsageBytes() const;
    double vramPressure() const;
    bool isVramThrottling() const;
    void setVramAwareCleaningEnabled(bool enabled);
    bool isVramAwareCleaningEnabled() const;
    void setCompetitiveModeEnabled(bool enabled);
    bool isCompetitiveModeEnabled() const;
private:
    void detectionLoop();
    bool detectFullscreenGame();
    bool detectKnownGame();
    std::wstring getProcessName(DWORD pid) const;
    void applyGameOptimizations(DWORD gamePid, const std::wstring& name);
    void restoreNormalOptimizations();
    DWORD findGamePidFromForeground();
    const GameProfile* matchGameProfile(const std::wstring& name) const;
    void applyVramMonitor();
    void initGameProfiles();
    std::thread m_thread;
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_gameDetected{false};
    std::atomic<bool> m_gameModeEnabled{true};
    std::atomic<bool> m_optimizationsEnabled{true};
    mutable std::mutex m_gameNameMutex;
    std::wstring m_currentGameName;
    std::atomic<DWORD> m_gamePid{0};
    mutable std::mutex m_optMutex;
    std::unordered_map<uint32_t, ProcessState> m_savedStates;
    std::atomic<bool> m_optimizationsApplied{false};
    HANDLE m_gameHandle{nullptr};
    std::vector<GameProfile> m_gameProfiles;
    std::atomic<bool> m_preGamePrepDone{false};
    std::chrono::steady_clock::time_point m_lastVramCheck;
    std::deque<VramSample> m_vramHistory;
    std::atomic<uint64_t> m_lastVramUsage{0};
    std::atomic<double> m_lastVramPressure{0.0};
    std::atomic<bool> m_vramThrottling{false};
    std::atomic<bool> m_vramAwareCleaning{true};
    std::atomic<bool> m_competitiveMode{false};
    bool m_timerResolutionSet{false};
    bool m_fileCacheTunedForGame{false};
    uint64_t m_originalFileCacheMin{0};
    uint64_t m_originalFileCacheMax{0};
    DWORD m_origGameCpuPriority{NORMAL_PRIORITY_CLASS};
    uint32_t m_origGamePagePriority{5};
    uint32_t m_origGameIoPriority{1};
    DWORD_PTR m_origGameAffinity{0};
    bool m_gameStateSaved{false};
    bool m_gamePageSaved{false};
    bool m_gameIoSaved{false};
    DWORD m_savedGamePid{0};
    std::wstring m_savedGameName;
    static constexpr size_t MAX_VRAM_SAMPLES{30};
    static constexpr double VRAM_WARNING_THRESHOLD{85.0};
    static constexpr double VRAM_CRITICAL_THRESHOLD{95.0};
};
} // namespace RAMFlux::GameMode
