#include "FluxMiningMode.h"
#include "core/EventBus.h"
#include "core/FluxCore.h"
#include "core/ModuleManager.h"
#include "core/TransactionJournal.h"
#include "shared/Constants.h"
#include "core/Logger.h"
#include "process/ProcessCache.h"
#include "ntapi/FluxNTAPI.h"
#include "cleaner/FluxCleaner.h"
#include <psapi.h>
#include <chrono>
#include <thread>
#include <algorithm>
#include <exception>
#include "shared/ProcessUtils.h"
namespace RAMFlux::Mining {
using RAMFlux::Core::Logger;
using RAMFlux::Core::FluxCore;
using RAMFlux::Cleaner::FluxCleaner;
FluxMiningMode::FluxMiningMode() = default;
FluxMiningMode::~FluxMiningMode() { shutdown(); }
bool FluxMiningMode::initialize() {
    Logger::instance().info("[FluxMiningMode] Initializing...");
    const auto recovered = Core::recoverPendingTransactions(L"miningmode");
    if(recovered.total() > 0) {
        Logger::instance().info(std::string("[FluxMiningMode] Journal recovery: ")
            + std::to_string(recovered.restored) + " restored, "
            + std::to_string(recovered.skipped) + " skipped, "
            + std::to_string(recovered.kept) + " kept");
    }
    m_running = true;
    m_thread = std::thread(&FluxMiningMode::detectionLoop, this);
    Logger::instance().info("[FluxMiningMode] Detection thread started");
    return true;
}
void FluxMiningMode::shutdown() {
    if (m_running.exchange(false)) {
        if (m_thread.joinable()) { m_thread.join(); }
        restoreNormalOptimizations();
        Logger::instance().info("[FluxMiningMode] Shutdown complete");
    }
}
std::string FluxMiningMode::name() const { return "FluxMiningMode"; }
std::wstring FluxMiningMode::getProcessName(DWORD pid) const {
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
bool FluxMiningMode::detectKnownMiner() {
    auto entries = Process::ProcessCache::instance().processes();
    auto knownMiners = Constants::knownMiners();
    for (const auto& e : entries) {
        std::wstring exeName(e.name);
        if (exeName.empty()) continue;
        std::transform(exeName.begin(), exeName.end(), exeName.begin(), ::towlower);
        for (const auto& miner : knownMiners) {
            std::wstring wminer(miner.begin(), miner.end());
            if (exeName == wminer) {
                std::lock_guard<std::mutex> lock(m_minerNameMutex);
                m_currentMinerName = exeName;
                m_minerPid = e.pid;
                return true;
            }
        }
    }
    return false;
}
int FluxMiningMode::getMinerCount() {
    auto entries = Process::ProcessCache::instance().processes();
    auto knownMiners = Constants::knownMiners();
    int count = 0;
    for (const auto& e : entries) {
        std::wstring exeName(e.name);
        if (exeName.empty()) continue;
        std::transform(exeName.begin(), exeName.end(), exeName.begin(), ::towlower);
        for (const auto& miner : knownMiners) {
            std::wstring wminer(miner.begin(), miner.end());
            if (exeName.find(wminer) != std::wstring::npos) {
                count++;
                break;
            }
        }
    }
    return count;
}
void FluxMiningMode::applyMiningOptimizations(DWORD minerPid) {
    bool firstApply = !m_optimizationsApplied.load();
    m_optimizationsApplied = true; // partial apply must still be restorable
    Logger::instance().info(std::string("[FluxMiningMode] Applying mining optimizations for PID ")
        + std::to_string(minerPid) + (firstApply ? "" : " (re-apply)"));
    if (firstApply) {
        NtApi::pinProcessToBestNumaNode(minerPid);
        Logger::instance().info("[FluxMiningMode] Miner pinned to best NUMA node");
        NtApi::setTimerResolution(Constants::MM_TIMER_RESOLUTION_MS);
        m_timerResolutionSet = true;
        if(!m_fileCacheTunedForMining) {
            uint64_t origMin = 0, origMax = 0;
            if(NtApi::getSystemFileCacheLimits(origMin, origMax)) {
                m_originalFileCacheMin = origMin;
                m_originalFileCacheMax = origMax;
                uint64_t newMax = std::min(origMax, Constants::FC_MINING_CACHE_LIMIT_BYTES);
                if(newMax < origMax || origMax == 0) {
                    const bool journaled = origMax > 0 && Core::TransactionJournal::append([&]() {
                        Core::JournalEntry fe;
                        fe.id = L"miningmode:filecache";
                        fe.kind = L"fileCache";
                        fe.scope = L"miningmode";
                        fe.fileCacheMin = origMin;
                        fe.fileCacheMax = origMax;
                        return fe;
                    }());
                    if(origMax == 0 || journaled) {
                        if(NtApi::setSystemFileCacheSize(Constants::FC_MIN_CACHE_BYTES, Constants::FC_MINING_CACHE_LIMIT_BYTES)) {
                            m_fileCacheTunedForMining = true;
                            Logger::instance().info(std::string("[FluxMiningMode] File cache reduced to ")
                                + std::to_string(Constants::FC_MINING_CACHE_LIMIT_BYTES / (1024*1024)) + "MB for mining");
                        } else if(journaled) {
                            Core::TransactionJournal::remove(L"miningmode:filecache");
                        }
                    }
                }
            }
        }
        Logger::instance().info("[FluxMiningMode] Timer resolution set to 1ms for mining consistency");
        if (!m_coreParkingApplied) {
            m_originalCoreParkingPercent = NtApi::getCoreParkingMinCores();
            Core::JournalEntry cp;
            cp.id = L"miningmode:coreparking";
            cp.kind = L"coreParking";
            cp.scope = L"miningmode";
            cp.coreParkingMin = m_originalCoreParkingPercent;
            const bool journaled = Core::TransactionJournal::append(cp);
            if (journaled && NtApi::setCoreParkingMinCores(100)) {
                m_coreParkingApplied = true;
                Logger::instance().info("[FluxMiningMode] Core parking disabled for mining performance");
            } else if(journaled) {
                Core::TransactionJournal::remove(cp.id);
            }
        }
    }
    HANDLE minerHandle = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_SET_INFORMATION | PROCESS_VM_READ, FALSE, minerPid);
    if (minerHandle) {
        if(m_minerStateSaved && m_savedMinerPid != minerPid) {
            const std::wstring oldId = L"miningmode:pid:" + std::to_wstring(m_savedMinerPid);
            HANDLE hOld = OpenProcess(PROCESS_SET_INFORMATION | PROCESS_QUERY_INFORMATION, FALSE, m_savedMinerPid);
            if(hOld) {
                if(m_savedMinerName.empty() || ProcessUtils::verifyProcessName(hOld, m_savedMinerName)) {
                    bool ok = true;
                    if(m_minerProcessPrioritySaved && SetPriorityClass(hOld, m_origMinerCpuPriority) == 0) ok = false;
                    if(m_minerPagePrioritySaved && !NtApi::setProcessPagePriority(m_savedMinerPid, m_origMinerPagePriority)) ok = false;
                    if(m_minerIoPrioritySaved && !NtApi::setProcessIoPriority(m_savedMinerPid, m_origMinerIoPriority)) ok = false;
                    if(m_minerAffinitySaved && SetProcessAffinityMask(hOld, m_origMinerAffinity) == 0) ok = false;
                    if(ok) Core::TransactionJournal::remove(oldId);
                } else {
                    Core::TransactionJournal::remove(oldId); // PID reused
                }
                CloseHandle(hOld);
            } else if(!NtApi::isProcessRunning(m_savedMinerPid)) {
                Core::TransactionJournal::remove(oldId);
            }
            m_minerStateSaved = false;
        }
        if(!m_minerStateSaved) {
            DWORD origClass = GetPriorityClass(minerHandle);
            m_minerProcessPrioritySaved = (origClass != 0);
            if(origClass != 0) m_origMinerCpuPriority = origClass;
            int origPage = NtApi::getProcessPagePriority(minerPid);
            m_minerPagePrioritySaved = (origPage >= 0);
            if(origPage >= 0) m_origMinerPagePriority = static_cast<uint32_t>(origPage);
            int origIo = NtApi::getProcessIoPriority(minerPid);
            m_minerIoPrioritySaved = (origIo >= 0);
            if(origIo >= 0) m_origMinerIoPriority = static_cast<uint32_t>(origIo);
            DWORD_PTR procMask = 0, sysMask = 0;
            m_minerAffinitySaved = false;
            m_origMinerAffinity = 0;
            if(GetProcessAffinityMask(minerHandle, &procMask, &sysMask)) {
                m_origMinerAffinity = procMask;
                m_minerAffinitySaved = true;
            }
            {
                std::lock_guard<std::mutex> lk(m_minerNameMutex);
                m_savedMinerName = m_currentMinerName;
            }
            if(m_savedMinerName.empty()) m_savedMinerName = getProcessName(minerPid);
            m_savedMinerPid = minerPid;
            m_minerStateSaved = true;
            Core::JournalEntry je;
            je.id = L"miningmode:pid:" + std::to_wstring(minerPid);
            je.kind = L"process";
            je.scope = L"miningmode";
            je.pid = minerPid;
            je.processName = m_savedMinerName;
            je.originalPagePriority = static_cast<int>(m_origMinerPagePriority);
            je.pagePrioritySaved = m_minerPagePrioritySaved;
            je.originalProcessPriority = m_origMinerCpuPriority;
            je.processPrioritySaved = m_minerProcessPrioritySaved;
            je.originalIoPriority = static_cast<int>(m_origMinerIoPriority);
            je.ioPrioritySaved = m_minerIoPrioritySaved;
            je.originalAffinity = static_cast<uint64_t>(m_origMinerAffinity);
            je.affinitySaved = m_minerAffinitySaved;
            if(!Core::TransactionJournal::append(je)) {
                Logger::instance().warn("[FluxMiningMode] Failed to journal miner state; skipping miner changes");
                m_minerStateSaved = false;
                m_minerProcessPrioritySaved = false;
                m_minerPagePrioritySaved = false;
                m_minerIoPrioritySaved = false;
                m_minerAffinitySaved = false;
                CloseHandle(minerHandle);
                minerHandle = nullptr;
            }
        }
        if(minerHandle) {
            if(m_minerPagePrioritySaved) NtApi::setProcessPagePriority(minerHandle, Constants::MM_MINER_PAGE_PRIORITY);
            if(m_minerProcessPrioritySaved) SetPriorityClass(minerHandle, static_cast<DWORD>(Constants::MM_MINER_CPU_PRIORITY));
            if(m_minerIoPrioritySaved) NtApi::setProcessIoPriority(minerHandle, static_cast<uint32_t>(Constants::MM_MINER_IO_PRIORITY));
            if (firstApply) {
                uint32_t cpuCount = NtApi::getSystemCpuCount();
                uint64_t allCpus = (cpuCount >= 64) ? ~0ULL : (1ULL << cpuCount) - 1;
                NtApi::setProcessAffinity(minerPid, allCpus);
                Logger::instance().info(std::string("[FluxMiningMode] Miner CPU affinity set to ")
                    + std::to_string(cpuCount) + " cores");
            }
            CloseHandle(minerHandle);
            Logger::instance().info(std::string("[FluxMiningMode] Miner priority boosted (cpu=HIGH, io=HIGH, page=NORMAL)"));
        }
    }
    auto entries = Process::ProcessCache::instance().processes();
    uint32_t selfPid = GetCurrentProcessId();
    int bgCount = 0;
    std::lock_guard<std::mutex> lock(m_optMutex);
    for (const auto& e : entries) {
        if (e.pid == minerPid || e.pid == selfPid || e.pid <= 4) continue;
        if (e.workingSet < static_cast<uint64_t>(Constants::MM_BG_PROCESS_THRESHOLD_BYTES)) continue;
        HANDLE hProc = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_SET_INFORMATION, FALSE, e.pid);
        if (!hProc) continue;
        bool changed = false;
        auto itState = m_savedStates.find(e.pid);
        if (itState == m_savedStates.end()) {
            ProcessState state;
            state.processName = e.name;
            int origPage = NtApi::getProcessPagePriority(e.pid);
            if(origPage >= 0) {
                state.originalPagePriority = origPage;
                state.pagePrioritySaved = true;
            }
            DWORD origClass = GetPriorityClass(hProc);
            if(origClass != 0) {
                state.originalProcessPriority = origClass;
                state.processPrioritySaved = true;
            }
            int origIo = NtApi::getProcessIoPriority(e.pid);
            if(origIo >= 0) {
                state.originalIoPriority = static_cast<uint32_t>(origIo);
                state.ioPrioritySaved = true;
            }
            int targetPage = -1;
            if(state.pagePrioritySaved) {
                if(e.workingSet >= static_cast<uint64_t>(Constants::MM_BG_PAGE_VERYLOW_THRESHOLD_BYTES)) {
                    targetPage = Constants::PAGE_PRIORITY_VERY_LOW;
                } else if(e.workingSet >= static_cast<uint64_t>(Constants::MM_BG_PAGE_LOW_THRESHOLD_BYTES)) {
                    targetPage = Constants::PAGE_PRIORITY_LOW;
                }
                if(targetPage == origPage) targetPage = -1;
            }
            const bool targetProc = state.processPrioritySaved &&
                (origClass == NORMAL_PRIORITY_CLASS
                 || origClass == ABOVE_NORMAL_PRIORITY_CLASS
                 || origClass == HIGH_PRIORITY_CLASS);
            const bool targetIo = state.ioPrioritySaved && origIo != 0;
            if(targetPage >= 0 || targetProc || targetIo) {
                Core::JournalEntry je;
                je.id = L"miningmode:pid:" + std::to_wstring(e.pid);
                je.kind = L"process";
                je.scope = L"miningmode";
                je.pid = e.pid;
                je.processName = e.name;
                je.originalPagePriority = state.originalPagePriority;
                je.pagePrioritySaved = state.pagePrioritySaved;
                je.originalProcessPriority = state.originalProcessPriority;
                je.processPrioritySaved = state.processPrioritySaved;
                je.originalIoPriority = static_cast<int>(state.originalIoPriority);
                je.ioPrioritySaved = state.ioPrioritySaved;
                if(Core::TransactionJournal::append(je)) {
                    if(targetPage >= 0) {
                        changed = NtApi::setProcessPagePriority(e.pid, targetPage) || changed;
                    }
                    if(targetProc) {
                        changed = (SetPriorityClass(hProc, BELOW_NORMAL_PRIORITY_CLASS) != 0) || changed;
                    }
                    if(targetIo) {
                        changed = NtApi::setProcessIoPriority(e.pid, 0) || changed;
                    }
                    if(changed) {
                        m_savedStates[e.pid] = state;
                        ++bgCount;
                    } else {
                        Core::TransactionJournal::remove(je.id);
                    }
                } else {
                    Logger::instance().warn("[FluxMiningMode] Journal write failed; skipping PID "
                        + std::to_string(e.pid));
                }
            }
        } else {
            auto& state = itState->second;
            if(state.pagePrioritySaved) {
                if (e.workingSet >= static_cast<uint64_t>(Constants::MM_BG_PAGE_VERYLOW_THRESHOLD_BYTES)) {
                    changed = NtApi::setProcessPagePriority(e.pid, Constants::PAGE_PRIORITY_VERY_LOW) || changed;
                } else if (e.workingSet >= static_cast<uint64_t>(Constants::MM_BG_PAGE_LOW_THRESHOLD_BYTES)) {
                    changed = NtApi::setProcessPagePriority(e.pid, Constants::PAGE_PRIORITY_LOW) || changed;
                }
            }
            if(state.processPrioritySaved
                && (state.originalProcessPriority == NORMAL_PRIORITY_CLASS
                    || state.originalProcessPriority == ABOVE_NORMAL_PRIORITY_CLASS
                    || state.originalProcessPriority == HIGH_PRIORITY_CLASS)) {
                changed = SetPriorityClass(hProc, BELOW_NORMAL_PRIORITY_CLASS) || changed;
            }
            if(state.ioPrioritySaved) {
                changed = NtApi::setProcessIoPriority(e.pid, 0) || changed;
            }
            if(changed) ++bgCount;
        }
        CloseHandle(hProc);
    }
    m_backgroundThrottleCount = bgCount;
    m_optimizationsApplied = true;
    m_lastReapplyTime = std::chrono::steady_clock::now();
    Logger::instance().info(std::string("[FluxMiningMode] Background throttled: ")
        + std::to_string(bgCount) + " processes");
}
void FluxMiningMode::restoreNormalOptimizations() {
    if (!m_optimizationsApplied.load()) return;
    Logger::instance().info("[FluxMiningMode] Restoring normal optimizations...");
    std::lock_guard<std::mutex> lock(m_optMutex);
    int restored = 0;
    for (const auto& [pid, state] : m_savedStates) {
        const std::wstring journalId = L"miningmode:pid:" + std::to_wstring(pid);
        HANDLE hProc = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_SET_INFORMATION, FALSE, pid);
        if (!hProc) {
            if(!NtApi::isProcessRunning(pid)) Core::TransactionJournal::remove(journalId);
            continue;
        }
        if(!state.processName.empty() && !ProcessUtils::verifyProcessName(hProc, state.processName)) {
            CloseHandle(hProc);
            Core::TransactionJournal::remove(journalId); // PID reused
            continue;
        }
        bool ok = true;
        if(state.pagePrioritySaved) {
            if(!NtApi::setProcessPagePriority(pid, state.originalPagePriority)) ok = false;
        }
        if(state.processPrioritySaved) {
            if(SetPriorityClass(hProc, state.originalProcessPriority) == 0) ok = false;
        }
        if(state.ioPrioritySaved) {
            if(!NtApi::setProcessIoPriority(pid, static_cast<uint32_t>(state.originalIoPriority))) ok = false;
        }
        CloseHandle(hProc);
        if(ok) {
            Core::TransactionJournal::remove(journalId);
            ++restored;
        }
    }
    m_savedStates.clear();
    m_optimizationsApplied = false;
    m_backgroundThrottleCount = 0;
    if(m_minerStateSaved && m_savedMinerPid != 0) {
        const std::wstring journalId = L"miningmode:pid:" + std::to_wstring(m_savedMinerPid);
        HANDLE hM = OpenProcess(PROCESS_SET_INFORMATION | PROCESS_QUERY_INFORMATION, FALSE, m_savedMinerPid);
        if(hM) {
            if(m_savedMinerName.empty() || ProcessUtils::verifyProcessName(hM, m_savedMinerName)) {
                bool ok = true;
                if(m_minerProcessPrioritySaved && SetPriorityClass(hM, m_origMinerCpuPriority) == 0) ok = false;
                if(m_minerPagePrioritySaved && !NtApi::setProcessPagePriority(m_savedMinerPid, m_origMinerPagePriority)) ok = false;
                if(m_minerIoPrioritySaved && !NtApi::setProcessIoPriority(m_savedMinerPid, static_cast<uint32_t>(m_origMinerIoPriority))) ok = false;
                if(m_minerAffinitySaved && SetProcessAffinityMask(hM, m_origMinerAffinity) == 0) ok = false;
                if(ok) Core::TransactionJournal::remove(journalId);
            } else {
                Core::TransactionJournal::remove(journalId); // PID reused
            }
            CloseHandle(hM);
        } else if(!NtApi::isProcessRunning(m_savedMinerPid)) {
            Core::TransactionJournal::remove(journalId);
        }
        m_minerStateSaved = false;
        m_savedMinerPid = 0;
        m_savedMinerName.clear();
        m_minerProcessPrioritySaved = false;
        m_minerPagePrioritySaved = false;
        m_minerIoPrioritySaved = false;
        m_minerAffinitySaved = false;
    }
    if (m_timerResolutionSet) {
        NtApi::setTimerResolution(15);
        m_timerResolutionSet = false;
    }
    if (m_coreParkingApplied) {
        if(NtApi::setCoreParkingMinCores(m_originalCoreParkingPercent)) {
            Core::TransactionJournal::remove(L"miningmode:coreparking");
        }
        m_coreParkingApplied = false;
        Logger::instance().info("[FluxMiningMode] Core parking restored to original value");
    }
    if(m_fileCacheTunedForMining && m_originalFileCacheMax > 0) {
        if(NtApi::setSystemFileCacheSize(m_originalFileCacheMin, m_originalFileCacheMax)) {
            Core::TransactionJournal::remove(L"miningmode:filecache");
        }
        m_fileCacheTunedForMining = false;
        Logger::instance().info("[FluxMiningMode] File cache restored to original size");
    }
    Logger::instance().info(std::string("[FluxMiningMode] Restored ") + std::to_string(restored) + " processes");
}
void FluxMiningMode::detectionLoop() {
    while (m_running) {
        try {
            if (m_miningModeEnabled) {
                bool detected = detectKnownMiner();
                bool previous = m_miningDetected.exchange(detected);
                if (detected && !previous) {
                    DWORD minerPid;
                    std::wstring mName;
                    {
                        std::lock_guard<std::mutex> lock(m_minerNameMutex);
                        minerPid = m_minerPid.load();
                        mName = m_currentMinerName;
                    }
                    Logger::instance().info(std::string("[FluxMiningMode] Miner detected: ")
                        + std::string(mName.begin(), mName.end()));
                    applyMiningOptimizations(minerPid);
                    Logger::instance().info("[FluxMiningMode] Activating Mining profile");
                    Core::EventBus::instance().post(Constants::EventType::MiningDetected);
                } else if (detected && previous) {
                    auto now = std::chrono::steady_clock::now();
                    auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
                        now - m_lastReapplyTime).count();
                    if (elapsed >= REAPPLY_INTERVAL_SEC) {
                        DWORD minerPid = m_minerPid.load();
                        if (minerPid != 0) {
                            applyMiningOptimizations(minerPid);
                        }
                    }
                } else if (!detected && previous) {
                    Logger::instance().info("[FluxMiningMode] Mining ended, restoring normal mode");
                    restoreNormalOptimizations();
                    {
                        std::lock_guard<std::mutex> lock(m_minerNameMutex);
                        m_currentMinerName.clear();
                    }
                    m_minerPid = 0;
                    Core::EventBus::instance().post(Constants::EventType::MiningEnded);
                }
            }
        } catch (const std::exception& e) {
            Logger::instance().error(std::string("[FluxMiningMode] Error: ") + e.what());
        } catch (...) {
            Logger::instance().error("[FluxMiningMode] Unknown error");
        }
        std::this_thread::sleep_for(std::chrono::seconds(DETECTION_INTERVAL_SEC));
    }
}
bool FluxMiningMode::isMiningRunning() const { return m_miningDetected.load(); }
DWORD FluxMiningMode::currentMinerPid() const { return m_minerPid.load(); }
std::wstring FluxMiningMode::currentMinerName() const {
    std::lock_guard<std::mutex> lock(m_minerNameMutex);
    return m_currentMinerName;
}
void FluxMiningMode::setMiningModeEnabled(bool enabled) { m_miningModeEnabled.store(enabled); }
bool FluxMiningMode::isMiningModeEnabled() const { return m_miningModeEnabled.load(); }
void FluxMiningMode::setCoreParkingDisabled(bool disabled) { m_coreParkingDisabled.store(disabled); }
bool FluxMiningMode::isCoreParkingDisabled() const { return m_coreParkingDisabled.load(); }
} // namespace RAMFlux::Mining
