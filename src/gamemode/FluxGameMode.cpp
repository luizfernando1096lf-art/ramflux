// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "FluxGameMode.h"
#include "core/EventBus.h"
#include "core/FluxCore.h"
#include "core/ModuleManager.h"
#include "shared/Constants.h"
#include <windows.h>
#include "core/Logger.h"
#include "process/ProcessCache.h"
#include "ntapi/FluxNTAPI.h"
#include "cleaner/FluxCleaner.h"
#include <psapi.h>
#include <chrono>
#include <thread>
#include <algorithm>
#include <exception>
#include <deque>
#include "shared/ProcessUtils.h"
namespace RAMFlux::GameMode {
using RAMFlux::Core::Logger;
using RAMFlux::Core::FluxCore;
using RAMFlux::Cleaner::FluxCleaner;
void FluxGameMode::initGameProfiles() {
    m_gameProfiles = {
        { L"csgo.exe", L"Counter-Strike 2", 2ULL*1024*1024*1024, 8ULL*1024*1024*1024, true, ABOVE_NORMAL_PRIORITY_CLASS, 2, 5, true, true, true },
        { L"valorant.exe", L"Valorant", 1ULL*1024*1024*1024, 6ULL*1024*1024*1024, true, HIGH_PRIORITY_CLASS, 2, 5, true, true, true },
        { L"fortnite.exe", L"Fortnite", 4ULL*1024*1024*1024, 12ULL*1024*1024*1024, false, ABOVE_NORMAL_PRIORITY_CLASS, 2, 5, true, false, false },
        { L"cod.exe", L"Call of Duty", 4ULL*1024*1024*1024, 16ULL*1024*1024*1024, false, ABOVE_NORMAL_PRIORITY_CLASS, 2, 5, true, false, false },
        { L"cyberpunk2077.exe", L"Cyberpunk 2077", 6ULL*1024*1024*1024, 16ULL*1024*1024*1024, false, ABOVE_NORMAL_PRIORITY_CLASS, 2, 5, true, false, false },
        { L"eldenring.exe", L"Elden Ring", 3ULL*1024*1024*1024, 12ULL*1024*1024*1024, false, ABOVE_NORMAL_PRIORITY_CLASS, 2, 5, true, false, false },
        { L"dota2.exe", L"Dota 2", 1ULL*1024*1024*1024, 6ULL*1024*1024*1024, true, ABOVE_NORMAL_PRIORITY_CLASS, 2, 5, true, true, true },
        { L"leagueoflegends.exe", L"League of Legends", 1ULL*1024*1024*1024, 6ULL*1024*1024*1024, true, ABOVE_NORMAL_PRIORITY_CLASS, 2, 5, true, true, true },
        { L"overwatch.exe", L"Overwatch 2", 2ULL*1024*1024*1024, 8ULL*1024*1024*1024, true, ABOVE_NORMAL_PRIORITY_CLASS, 2, 5, true, true, true },
        { L"apexlegends.exe", L"Apex Legends", 3ULL*1024*1024*1024, 8ULL*1024*1024*1024, false, ABOVE_NORMAL_PRIORITY_CLASS, 2, 5, true, false, false },
        { L"warzone.exe", L"Warzone", 4ULL*1024*1024*1024, 16ULL*1024*1024*1024, false, ABOVE_NORMAL_PRIORITY_CLASS, 2, 5, true, false, false },
    };
}
FluxGameMode::FluxGameMode() {
    initGameProfiles();
}
FluxGameMode::~FluxGameMode() { shutdown(); }
bool FluxGameMode::initialize() {
    Logger::instance().info("[FluxGameMode] Initializing...");
    m_running = true;
    m_thread = std::thread(&FluxGameMode::detectionLoop, this);
    Logger::instance().info("[FluxGameMode] Detection thread started");
    return true;
}
void FluxGameMode::shutdown() {
    if (m_running.exchange(false)) {
        if (m_thread.joinable()) { m_thread.join(); }
        if (m_gameDetected.load()) { restoreNormalOptimizations(); }
        Logger::instance().info("[FluxGameMode] Shutdown complete");
    }
}
std::string FluxGameMode::name() const { return "FluxGameMode"; }
DWORD FluxGameMode::findGamePidFromForeground() {
    HWND foreground = GetForegroundWindow();
    if (!foreground) return 0;
    DWORD pid = 0;
    GetWindowThreadProcessId(foreground, &pid);
    return pid;
}
std::wstring FluxGameMode::getProcessName(DWORD pid) const {
    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if (!hProcess) return L"";
    wchar_t name[MAX_PATH];
    DWORD size = MAX_PATH;
    std::wstring result;
    if (QueryFullProcessImageNameW(hProcess, 0, name, &size)) {
        std::wstring fullPath(name);
        auto pos = fullPath.find_last_of(L"\\/");
        result = (pos != std::wstring::npos) ? fullPath.substr(pos + 1) : fullPath;
    }
    CloseHandle(hProcess);
    return result;
}
const GameProfile* FluxGameMode::matchGameProfile(const std::wstring& name) const {
    std::wstring lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::towlower);
    for(const auto& gp : m_gameProfiles) {
        std::wstring gpLower = gp.executable;
        std::transform(gpLower.begin(), gpLower.end(), gpLower.begin(), ::towlower);
        if(lower == gpLower) return &gp;
    }
    return nullptr;
}
void FluxGameMode::applyGameOptimizations(DWORD gamePid, const std::wstring& name) {
    if (m_optimizationsApplied.load()) return;
    if(!m_fileCacheTunedForGame) {
        uint64_t origMin = 0, origMax = 0;
        if(NtApi::getSystemFileCacheLimits(origMin, origMax)) {
            m_originalFileCacheMin = origMin;
            m_originalFileCacheMax = origMax;
            uint64_t newMax = std::min(origMax, Constants::FC_GAME_CACHE_LIMIT_BYTES);
            if(newMax < origMax || origMax == 0) {
                if(NtApi::setSystemFileCacheSize(Constants::FC_MIN_CACHE_BYTES, Constants::FC_GAME_CACHE_LIMIT_BYTES)) {
                    m_fileCacheTunedForGame = true;
                    Logger::instance().info(std::string("[FluxGameMode] File cache reduced to ")
                        + std::to_string(Constants::FC_GAME_CACHE_LIMIT_BYTES / (1024*1024)) + "MB for gaming");
                }
            }
        }
    }
    Logger::instance().info(std::string("[FluxGameMode] Applying game optimizations for PID ")
        + std::to_string(gamePid) + " (" + std::string(name.begin(), name.end()) + ")");
    auto* profile = matchGameProfile(name);
    if(profile) {
        Logger::instance().info(std::string("[FluxGameMode] Matched profile: ") + std::string(profile->displayName.begin(), profile->displayName.end()));
    }
    bool competitive = profile ? profile->competitive : m_competitiveMode.load();
    if(competitive) {
        m_competitiveMode.store(true);
        Logger::instance().info("[FluxGameMode] Competitive mode ON");
    }
    if(!m_preGamePrepDone.load()) {
        Logger::instance().info("[FluxGameMode] Pre-game memory preparation...");
        auto* cleaner = dynamic_cast<FluxCleaner*>(
            FluxCore::instance().moduleManager().getModule("FluxCleaner"));
        if(cleaner) {
            cleaner->prepareForGame();
        }
        m_preGamePrepDone = true;
    }
    int targetCpuPrio = profile ? profile->cpuPriority : static_cast<int>(ABOVE_NORMAL_PRIORITY_CLASS);
    int targetIoPrio = profile ? profile->ioPriority : 2;
    int targetPagePrio = profile ? profile->pagePriority : Constants::PAGE_PRIORITY_NORMAL;
    HANDLE hGame = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_SET_INFORMATION | PROCESS_VM_READ, FALSE, gamePid);
    if(hGame && !ProcessUtils::verifyProcessName(hGame, name)) {
        CloseHandle(hGame);
        hGame = nullptr;
    }
    if(m_gameHandle) { CloseHandle(m_gameHandle); m_gameHandle = nullptr; }
    m_gameHandle = hGame;
    if (m_gameHandle) {
        DWORD origCpu = GetPriorityClass(m_gameHandle);
        if(origCpu != 0) {
            m_origGameCpuPriority = origCpu;
        }
        int origPage = NtApi::getProcessPagePriority(gamePid);
        m_gamePageSaved = (origPage >= 0);
        if(m_gamePageSaved) {
            m_origGamePagePriority = static_cast<uint32_t>(origPage);
        }
        int origIo = NtApi::getProcessIoPriority(gamePid);
        m_gameIoSaved = (origIo >= 0);
        if(m_gameIoSaved) {
            m_origGameIoPriority = static_cast<uint32_t>(origIo);
        }
        DWORD_PTR procMask = 0, sysMask = 0;
        m_origGameAffinity = 0;
        if(GetProcessAffinityMask(m_gameHandle, &procMask, &sysMask)) m_origGameAffinity = procMask;
        m_savedGameName = name;
        m_gameStateSaved = true;
        if(m_gamePageSaved) NtApi::setProcessPagePriority(m_gameHandle, targetPagePrio);
        if(origCpu != 0) SetPriorityClass(m_gameHandle, static_cast<DWORD>(targetCpuPrio));
        if(m_gameIoSaved) NtApi::setProcessIoPriority(m_gameHandle, static_cast<uint32_t>(targetIoPrio));
        CloseHandle(m_gameHandle);
        m_gameHandle = nullptr;
        Logger::instance().info(std::string("[FluxGameMode] Game priority boosted (cpu=")
            + std::to_string(targetCpuPrio) + ", io=" + std::to_string(targetIoPrio)
            + ", page=" + std::to_string(targetPagePrio) + ")");
    }
    if(competitive) {
        NtApi::setTimerResolution(Constants::GM_TIMER_RESOLUTION_MS);
        m_timerResolutionSet = true;
        Logger::instance().info("[FluxGameMode] Timer resolution set to 1ms for competitive mode");
    }
    NtApi::pinProcessToBestNumaNode(gamePid);
    Logger::instance().info("[FluxGameMode] Game pinned to best NUMA node for performance");
    auto entries = Process::ProcessCache::instance().processes();
    uint32_t selfPid = GetCurrentProcessId();
    int bgCount = 0;
    std::lock_guard<std::mutex> lock(m_optMutex);
    m_savedStates.clear();
    for (const auto& e : entries) {
        if (e.pid == gamePid || e.pid == selfPid || e.pid <= 4) continue;
        if (e.workingSet < static_cast<uint64_t>(Constants::GM_BG_PROCESS_THRESHOLD_BYTES)) continue;
        HANDLE hProc = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_SET_INFORMATION, FALSE, e.pid);
        if (!hProc) continue;
        ProcessState state;
        state.processName = e.name;
        bool changed = false;
        int origPage = NtApi::getProcessPagePriority(e.pid);
        if(origPage >= 0) {
            state.originalPagePriority = origPage;
            state.pagePrioritySaved = true;
            if (e.workingSet >= static_cast<uint64_t>(Constants::GM_BG_PAGE_VERYLOW_THRESHOLD_BYTES)) {
                changed = NtApi::setProcessPagePriority(e.pid, Constants::PAGE_PRIORITY_VERY_LOW) || changed;
            } else if (e.workingSet >= static_cast<uint64_t>(Constants::GM_BG_PAGE_LOW_THRESHOLD_BYTES)) {
                changed = NtApi::setProcessPagePriority(e.pid, Constants::PAGE_PRIORITY_LOW) || changed;
            }
        }
        DWORD origClass = GetPriorityClass(hProc);
        if(origClass != 0) {
            state.originalProcessPriority = origClass;
            state.processPrioritySaved = true;
            if (origClass == NORMAL_PRIORITY_CLASS
                || origClass == ABOVE_NORMAL_PRIORITY_CLASS
                || origClass == HIGH_PRIORITY_CLASS) {
                changed = SetPriorityClass(hProc, BELOW_NORMAL_PRIORITY_CLASS) || changed;
            }
        }
        int origIo = NtApi::getProcessIoPriority(e.pid);
        if(origIo >= 0) {
            state.originalIoPriority = static_cast<uint32_t>(origIo);
            state.ioPrioritySaved = true;
            changed = NtApi::setProcessIoPriority(e.pid, 0) || changed;
        }
        CloseHandle(hProc);
        if(changed) {
            m_savedStates[e.pid] = state;
            ++bgCount;
        }
    }
    m_optimizationsApplied = true;
    Logger::instance().info(std::string("[FluxGameMode] Background throttled: ")
        + std::to_string(bgCount) + " processes");
}
void FluxGameMode::applyVramMonitor() {
    auto vmem = NtApi::getVideoMemoryInfo();
    m_lastVramUsage.store(vmem.currentUsage);
    m_lastVramPressure.store(vmem.pressurePercent);
    bool throttling = (vmem.currentUsage > vmem.budget && vmem.budget > 0);
    m_vramThrottling.store(throttling);
    VramSample sample;
    sample.time = std::chrono::steady_clock::now();
    sample.usage = vmem.currentUsage;
    sample.budget = vmem.budget;
    sample.pressure = vmem.pressurePercent;
    m_vramHistory.push_back(sample);
    while(m_vramHistory.size() > MAX_VRAM_SAMPLES)
        m_vramHistory.pop_front();
    if(!m_vramAwareCleaning.load()) return;
    if(vmem.pressurePercent >= VRAM_CRITICAL_THRESHOLD || throttling) {
        Logger::instance().warn(std::string("[FluxGameMode] VRAM critical: ")
            + std::to_string(static_cast<int>(vmem.pressurePercent)) + "%"
            + (throttling ? " (THROTTLING)" : ""));
        auto* cleaner = dynamic_cast<FluxCleaner*>(
            FluxCore::instance().moduleManager().getModule("FluxCleaner"));
        if(cleaner && cleaner->canClean()) {
            cleaner->selectiveClean();
        }
    } else if(vmem.pressurePercent >= VRAM_WARNING_THRESHOLD) {
        auto* cleaner = dynamic_cast<FluxCleaner*>(
            FluxCore::instance().moduleManager().getModule("FluxCleaner"));
        if(cleaner && cleaner->canClean()) {
            uint64_t standbyBytes = NtApi::getStandbyMemorySize();
            if(standbyBytes > 256ULL * 1024 * 1024) {
                cleaner->selectiveClean();
            }
        }
    }
}
void FluxGameMode::restoreNormalOptimizations() {
    if (!m_optimizationsApplied.load()) return;
    Logger::instance().info("[FluxGameMode] Restoring normal optimizations...");
    std::lock_guard<std::mutex> lock(m_optMutex);
    int restored = 0;
    for (const auto& [pid, state] : m_savedStates) {
        HANDLE hProc = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_SET_INFORMATION, FALSE, pid);
        if (!hProc) continue;
        if(!state.processName.empty() && !ProcessUtils::verifyProcessName(hProc, state.processName)) {
            CloseHandle(hProc);
            continue;
        }
        if(state.pagePrioritySaved) NtApi::setProcessPagePriority(pid, state.originalPagePriority);
        if(state.processPrioritySaved) SetPriorityClass(hProc, state.originalProcessPriority);
        if(state.ioPrioritySaved) NtApi::setProcessIoPriority(pid, static_cast<int>(state.originalIoPriority));
        CloseHandle(hProc);
        ++restored;
    }
    m_savedStates.clear();
    m_optimizationsApplied = false;
    m_preGamePrepDone = false;
    m_vramHistory.clear();
    if(m_gameStateSaved && m_gamePid != 0) {
        HANDLE hG = OpenProcess(PROCESS_SET_INFORMATION | PROCESS_QUERY_INFORMATION, FALSE, m_gamePid);
        if(hG) {
            if(m_savedGameName.empty() || ProcessUtils::verifyProcessName(hG, m_savedGameName)) {
                SetPriorityClass(hG, m_origGameCpuPriority);
                if(m_gamePageSaved) NtApi::setProcessPagePriority(m_gamePid, m_origGamePagePriority);
                if(m_gameIoSaved) NtApi::setProcessIoPriority(m_gamePid, static_cast<uint32_t>(m_origGameIoPriority));
                if(m_origGameAffinity) SetProcessAffinityMask(hG, m_origGameAffinity);
            }
            CloseHandle(hG);
        }
        m_gameStateSaved = false;
        m_gamePageSaved = false;
        m_gameIoSaved = false;
        m_savedGameName.clear();
    }
    if(m_timerResolutionSet) {
        NtApi::setTimerResolution(15);
        m_timerResolutionSet = false;
    }
    if(m_fileCacheTunedForGame && m_originalFileCacheMax > 0) {
        NtApi::setSystemFileCacheSize(m_originalFileCacheMin, m_originalFileCacheMax);
        m_fileCacheTunedForGame = false;
        Logger::instance().info("[FluxGameMode] File cache restored to original size");
    }
    Logger::instance().info(std::string("[FluxGameMode] Restored ") + std::to_string(restored) + " processes");
}
bool FluxGameMode::detectKnownGame() {
    auto entries = Process::ProcessCache::instance().processes();
    auto knownGames = Constants::knownGames();
    bool found = false;
    std::wstring foundName;
    DWORD foundPid = 0;
    for (const auto& e : entries) {
        std::wstring exeName(e.name);
        std::transform(exeName.begin(), exeName.end(), exeName.begin(), ::towlower);
        for (const auto& game : knownGames) {
            std::wstring wgame(game.begin(), game.end());
            if (exeName == wgame) {
                found = true;
                foundName = exeName;
                foundPid = e.pid;
                break;
            }
        }
        if (found) break;
    }
    if (found) {
        std::lock_guard<std::mutex> lock(m_gameNameMutex);
        m_currentGameName = foundName;
        m_gamePid = foundPid;
    }
    return found;
}
bool FluxGameMode::detectFullscreenGame() {
    HWND foreground = GetForegroundWindow();
    if (!foreground) return false;
    DWORD pid = 0;
    if(GetWindowThreadProcessId(foreground, &pid) == 0 || pid == 0) return false;
    if (pid == GetCurrentProcessId()) return false;
    RECT windowRect;
    if (!GetWindowRect(foreground, &windowRect)) return false;
    int width = windowRect.right - windowRect.left;
    int height = windowRect.bottom - windowRect.top;
    int screenWidth = GetSystemMetrics(SM_CXSCREEN);
    int screenHeight = GetSystemMetrics(SM_CYSCREEN);
    bool isFullscreen = (width == screenWidth && height == screenHeight);
    if (isFullscreen) {
        wchar_t className[256]{};
        if(GetClassNameW(foreground, className, 256) == 0) return false;
        std::wstring cls(className);
        if (cls.find(L"Windows.UI.Core.CoreWindow") != std::wstring::npos
            || cls.find(L"Shell_TrayWnd") != std::wstring::npos) {
            return false;
        }
        auto fgName = getProcessName(pid);
        if (!fgName.empty()) {
            std::lock_guard<std::mutex> lock(m_gameNameMutex);
            m_currentGameName = fgName;
            m_gamePid = pid;
        }
    }
    return isFullscreen;
}
void FluxGameMode::detectionLoop() {
    int vramTick = 0;
    while (m_running) {
        try {
            if (m_gameModeEnabled) {
                bool detected = detectKnownGame() || detectFullscreenGame();
                bool previous = m_gameDetected.exchange(detected);
                if (detected && !previous) {
                    DWORD gamePid;
                    std::wstring gName;
                    {
                        std::lock_guard<std::mutex> lock(m_gameNameMutex);
                        gamePid = m_gamePid.load();
                        gName = m_currentGameName;
                    }
                    Logger::instance().info(std::string("[FluxGameMode] Game detected: ")
                        + std::string(gName.begin(), gName.end()));
                    if (m_optimizationsEnabled) {
                        applyGameOptimizations(gamePid, gName);
                    }
                    Logger::instance().info("[FluxGameMode] Activating Gaming profile");
                    Core::EventBus::instance().post(Constants::EventType::GameDetected);
                } else if (detected && previous) {
                    if(m_optimizationsEnabled && ++vramTick >= 2) {
                        vramTick = 0;
                        applyVramMonitor();
                    }
                } else if (!detected && previous) {
                    Logger::instance().info("[FluxGameMode] Game ended, restoring normal mode");
                    if (m_optimizationsEnabled) {
                        restoreNormalOptimizations();
                    }
                    {
                        std::lock_guard<std::mutex> lock(m_gameNameMutex);
                        m_currentGameName.clear();
                    }
                    m_gamePid = 0;
                    Core::EventBus::instance().post(Constants::EventType::GameEnded);
                }
            }
        } catch (const std::exception& e) {
            Logger::instance().error(std::string("[FluxGameMode] Error: ") + e.what());
        } catch (...) {
            Logger::instance().error("[FluxGameMode] Unknown error");
        }
        std::this_thread::sleep_for(std::chrono::seconds(2));
    }
}
bool FluxGameMode::isGameRunning() const { return m_gameDetected.load(); }
std::wstring FluxGameMode::currentGameName() const {
    std::lock_guard<std::mutex> lock(m_gameNameMutex);
    return m_currentGameName;
}
DWORD FluxGameMode::currentGamePid() const { return m_gamePid.load(); }
void FluxGameMode::setGameModeEnabled(bool enabled) { m_gameModeEnabled.store(enabled); }
bool FluxGameMode::isGameModeEnabled() const { return m_gameModeEnabled.load(); }
void FluxGameMode::setGameOptimizationsEnabled(bool enabled) { m_optimizationsEnabled.store(enabled); }
bool FluxGameMode::isGameOptimizationsEnabled() const { return m_optimizationsEnabled.load(); }
uint64_t FluxGameMode::vramUsageBytes() const { return m_lastVramUsage.load(); }
double FluxGameMode::vramPressure() const { return m_lastVramPressure.load(); }
bool FluxGameMode::isVramThrottling() const { return m_vramThrottling.load(); }
void FluxGameMode::setVramAwareCleaningEnabled(bool enabled) { m_vramAwareCleaning.store(enabled); }
bool FluxGameMode::isVramAwareCleaningEnabled() const { return m_vramAwareCleaning.load(); }
void FluxGameMode::setCompetitiveModeEnabled(bool enabled) { m_competitiveMode.store(enabled); }
bool FluxGameMode::isCompetitiveModeEnabled() const { return m_competitiveMode.load(); }
} // namespace RAMFlux::GameMode
