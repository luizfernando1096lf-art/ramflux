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
namespace RAMFlux::Mining {
struct ProcessState {
    int originalPagePriority{5};
    uint32_t originalProcessPriority{NORMAL_PRIORITY_CLASS};
    uint32_t originalIoPriority{1};
    bool pagePrioritySaved{false};
    bool processPrioritySaved{false};
    bool ioPrioritySaved{false};
    std::wstring processName;
};
class FluxMiningMode : public Core::IModule {
public:
    FluxMiningMode();
    ~FluxMiningMode() override;
    bool initialize() override;
    void shutdown() override;
    std::string name() const override;
    bool isMiningRunning() const;
    DWORD currentMinerPid() const;
    std::wstring currentMinerName() const;
    void setMiningModeEnabled(bool enabled);
    bool isMiningModeEnabled() const;
    void setCoreParkingDisabled(bool disabled);
    bool isCoreParkingDisabled() const;
    DWORD getMinerPid() const { return m_minerPid.load(); }
private:
    void detectionLoop();
    bool detectKnownMiner();
    std::wstring getProcessName(DWORD pid) const;
    void applyMiningOptimizations(DWORD minerPid);
    void restoreNormalOptimizations();
    int getMinerCount();
    std::thread m_thread;
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_miningDetected{false};
    std::atomic<bool> m_miningModeEnabled{true};
    mutable std::mutex m_minerNameMutex;
    std::wstring m_currentMinerName;
    std::atomic<DWORD> m_minerPid{0};
    mutable std::mutex m_optMutex;
    std::unordered_map<uint32_t, ProcessState> m_savedStates;
    std::atomic<bool> m_optimizationsApplied{false};
    std::atomic<bool> m_coreParkingDisabled{false};
    bool m_coreParkingApplied{false};
    uint32_t m_originalCoreParkingPercent{100};
    bool m_timerResolutionSet{false};
    bool m_fileCacheTunedForMining{false};
    uint64_t m_originalFileCacheMin{0};
    uint64_t m_originalFileCacheMax{0};
    DWORD m_origMinerCpuPriority{NORMAL_PRIORITY_CLASS};
    uint32_t m_origMinerPagePriority{5};
    uint32_t m_origMinerIoPriority{1};
    DWORD_PTR m_origMinerAffinity{0};
    bool m_minerProcessPrioritySaved{false};
    bool m_minerPagePrioritySaved{false};
    bool m_minerIoPrioritySaved{false};
    bool m_minerAffinitySaved{false};
    bool m_minerStateSaved{false};
    DWORD m_savedMinerPid{0};
    std::wstring m_savedMinerName;
    std::chrono::steady_clock::time_point m_lastReapplyTime;
    static constexpr int DETECTION_INTERVAL_SEC = 2;
    static constexpr int REAPPLY_INTERVAL_SEC = 30;
    int m_backgroundThrottleCount{0};
};
} // namespace RAMFlux::Mining
