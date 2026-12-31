// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <cstdint>
#include <vector>
#include <string>
#include <cstddef>
#include <chrono>
#include <unordered_map>
#include <windows.h>
namespace RAMFlux::NtApi {
bool clearStandbyList();
bool clearModifiedPageList();
bool clearWorkingSet();
bool clearCombinedPageList();
bool setProcessPriority(uint32_t pid, uint32_t priorityClass);
uint32_t getProcessPriority(uint32_t pid);
bool setProcessIoPriority(uint32_t pid, uint32_t priority);
bool setProcessIoPriority(HANDLE hProcess, uint32_t priority);
int getProcessIoPriority(uint32_t pid);
bool clearSystemFileCache();
uint64_t getStandbyMemorySize();
uint64_t getCompressedMemorySize();
uint64_t getCompressionTotalData();
double getCompressionRatio();
uint64_t getWorkingSetSize(uint32_t processId);
uint64_t getPrivateWorkingSet(uint32_t processId);
bool trimProcessWorkingSet(uint32_t processId);
// Memory priority (Windows 8+): MEMORY_PRIORITY_VERY_LOW..MEMORY_PRIORITY_NORMAL (1..5)
int getProcessMemoryPriority(uint32_t pid);
bool setProcessMemoryPriority(uint32_t pid, uint32_t priority);
// Lowers memory priority, trims the working set (cold pages go to the
// low-priority standby list) and restores the original memory priority.
bool trimColdProcess(uint32_t pid);
bool trimAllProcesses();
std::vector<uint32_t> getProcessesWithLargeWS(uint64_t thresholdBytes);
void setProcessStandbyCache(const std::unordered_map<uint32_t, uint64_t>& cache);
uint64_t getProcessStandbyMemory(uint32_t processId);
uint64_t getProcessPageTableUsage(uint32_t processId);
    struct ProcessIoStats {    uint64_t readOps{0};
uint64_t writeOps{0};    uint64_t otherOps{0};
uint64_t readBytes{0};    uint64_t writeBytes{0};
uint64_t otherBytes{0}; };
uint32_t getProcessHandleCount(uint32_t pid);
ProcessIoStats getProcessIoStats(uint32_t pid);
uint64_t getProcessCreationTime(uint32_t pid);
uint64_t getTotalModifiedMemory();
struct PhysicalMemoryBreakdown {    uint64_t activePages{0};
uint64_t standbyPages{0};
uint64_t modifiedPages{0};
uint64_t modifiedNoWritePages{0};
uint64_t transitionPages{0};
uint64_t zeroPages{0};
uint64_t freePages{0};
uint64_t badPages{0};
uint64_t totalPages{0};
uint64_t pageSize{4096}; };
PhysicalMemoryBreakdown getPhysicalMemoryBreakdown();
bool isFullScreenAppActive();
    struct NumaInfo {    uint32_t highestNode{0};
std::vector<uint64_t> availableMemoryPerNode; };
NumaInfo getNumaInfo();
uint32_t getProcessNumaNode(uint32_t pid);
bool setProcessNumaAffinityByNode(uint32_t pid, uint32_t node);
struct ProcessNumaInfo {    uint32_t nodeNumber{0};
uint64_t availableMb{0};
uint64_t totalMb{0}; };
ProcessNumaInfo getPreferredNumaForProcess(uint32_t pid);
bool setProcessPagePriority(uint32_t pid, int priority);
bool setProcessPagePriority(HANDLE hProcess, int priority);
int getProcessPagePriority(uint32_t pid);
double getDiskQueueLength();
struct SysMainState {    bool running{false};
uint32_t pid{0};
uint32_t startupType{0}; };
SysMainState getSysMainServiceState();
bool setSysMainServiceEnabled(bool enabled);
struct HardFaultPrediction {    double score{0.0};
double currentFaultsPerSec{0.0};
double trendSlope{0.0};
double diskQueueLength{0.0};
double standbyGB{0.0};
bool warning{false}; };
HardFaultPrediction getHardFaultPrediction();
struct CompressionEfficiency {    double ratio{0.0};
double compressedGB{0.0};
double uncompressedGB{0.0};
bool harmful{false};
double savingsPercent{0.0}; };
CompressionEfficiency getCompressionEfficiency();
struct CompressionStoreInfo {    uint64_t totalPages{0};
uint64_t compressedPages{0};
uint64_t uncompressedPages{0};
uint64_t totalDataSize{0};
uint64_t compressedDataSize{0};
double averageCompressionRatio{0.0}; };
CompressionStoreInfo getCompressionStoreInfo();
uint64_t getProcessWsAge(uint32_t pid);
int trimIdleProcesses(uint64_t thresholdBytes, int idleSeconds);
uint64_t getProcessTotalFaults(uint32_t pid);
struct VideoMemoryInfo {    uint64_t dedicatedVideoMemory{0};
uint64_t dedicatedSystemMemory{0};    uint64_t sharedSystemMemory{0};
uint64_t currentUsage{0};    uint64_t currentReserved{0};
uint64_t budget{0};    bool hasDedicatedGpu{false};
double pressurePercent{0.0};    std::wstring adapterName; };
VideoMemoryInfo getVideoMemoryInfo();
struct GameMemoryPressure {    double vramPressure{0.0};
double systemPressure{0.0};    double combinedScore{0.0};
uint64_t vramUsage{0};    uint64_t vramBudget{0};
uint64_t systemFreeGB{0};    bool vramThrottling{false};
bool recommendClean{false}; };
GameMemoryPressure getGameMemoryPressure();
bool setTimerResolution(int ms);
struct PageFileInfo {    std::wstring path;
uint64_t currentSize{0};    uint64_t minimumSize{0};
uint64_t maximumSize{0};    uint64_t totalUsage{0};
uint64_t peakUsage{0};    double usagePercent{0.0};
bool isSystemManaged{false}; };
struct PageFileRecommendation {    uint64_t recommendedMinMB{0};
uint64_t recommendedMaxMB{0};    std::wstring recommendedDrive;
double currentPressure{0.0};    bool shouldResize{false};
bool shouldMove{false};    std::string reason; };
std::vector<PageFileInfo> getPageFileInfo();
PageFileRecommendation getPageFileRecommendation();
bool setPageFileSize(const std::wstring& path, uint64_t initialMB, uint64_t maximumMB);
struct PowerStatus {    bool onAC{true};
uint8_t batteryPercent{100};
uint32_t batteryLifeSeconds{0};
bool charging{false}; };
PowerStatus getPowerStatus();
bool enablePrivilege(const wchar_t* privilegeName);
bool disablePrivilege(const wchar_t* privilegeName);
bool isPrivilegeEnabled(const wchar_t* privilegeName);
class ScopedPrivilege {
    const wchar_t* m_name;
    bool m_previouslyEnabled;
    bool m_weEnabled;
public:
    explicit ScopedPrivilege(const wchar_t* name) noexcept : m_name(name), m_previouslyEnabled(false), m_weEnabled(false) {
        m_previouslyEnabled = isPrivilegeEnabled(name);
        if(!m_previouslyEnabled) {
            m_weEnabled = enablePrivilege(name);
        }
    }
    ~ScopedPrivilege() noexcept { if(m_weEnabled) disablePrivilege(m_name); }
    ScopedPrivilege(const ScopedPrivilege&) = delete;
    ScopedPrivilege& operator=(const ScopedPrivilege&) = delete;
    ScopedPrivilege(ScopedPrivilege&&) = delete;
    ScopedPrivilege& operator=(ScopedPrivilege&&) = delete;
    bool isEnabled() const noexcept { return m_previouslyEnabled || m_weEnabled; }
};
struct SystemCacheInfo {    uint64_t currentSize{0};
uint64_t peakSize{0};
uint64_t faults{0}; };
struct PagedPoolInfo {    uint32_t currentSize{0};
uint32_t peakSize{0};
uint32_t limit{0}; };
struct CompressionInfo {    bool engineEnabled{false};
uint32_t compressThreshold{0};
uint32_t swapfileCompression{0}; };
SystemCacheInfo getSystemCacheInfo();
PagedPoolInfo getPagedPoolInfo();
CompressionInfo getCompressionInfo();
bool setCompressionEnabled(bool enabled);
bool setProcessAffinity(uint32_t pid, uint64_t affinityMask);
uint64_t getProcessAffinity(uint32_t pid);
uint32_t getSystemCpuCount();
bool isProcessRunning(uint32_t pid);
struct CacheTopology {    uint32_t l1CacheKB{0};
uint32_t l2CacheKB{0};    uint32_t l3CacheKB{0};
uint32_t l1Associativity{0};    uint32_t l2Associativity{0};
uint32_t l3Associativity{0};    uint32_t l1LineSize{0};
uint32_t l2LineSize{0};    uint32_t l3LineSize{0};
uint32_t logicalProcessors{0};    uint32_t physicalCores{0};
uint32_t sockets{0}; };
struct CachePressureInfo {    double l1Pressure{0.0};
double l2Pressure{0.0};    double l3Pressure{0.0};
double overallCachePressure{0.0};    uint32_t processesSharingL3{0};
uint64_t totalWsOfSharers{0};    double cacheScore{0.0};
bool l3Contended{false}; };
CacheTopology getCacheTopology();
CachePressureInfo getCachePressure();
enum class CompressionStoreMode {    Auto = 0,
MaxCompression = 1,    MaxPerformance = 2 };
struct StoreDecoderPoolInfo {    uint32_t currentPages{0};
uint32_t maxPages{0};    uint32_t allocatedPages{0};
uint32_t freePages{0};    double hitRate{0.0};
uint64_t totalRequests{0};    uint64_t cacheHits{0};
bool poolExhausted{false}; };
struct AdvancedCompressionInfo {    CompressionStoreMode currentMode{CompressionStoreMode::Auto};
double ratio{0.0};    double compressedGB{0.0};
double uncompressedGB{0.0};    double savingsPercent{0.0};
double decoderPoolHitRate{0.0};    uint32_t decoderPoolUsagePercent{0};
bool harmful{false}; };
StoreDecoderPoolInfo getStoreDecoderPoolInfo();
bool setStoreDecoderPoolSize(uint32_t maxPages);
bool setCompressionStoreMode(CompressionStoreMode mode);
AdvancedCompressionInfo getAdvancedCompressionInfo();
// Network monitoring via IP Helper API
struct ProcessNetStats {
    uint32_t pid{0};
    std::wstring name;
    uint32_t tcpConnections{0};
    uint32_t udpConnections{0};
};
std::vector<ProcessNetStats> getProcessNetStats();
// Network QoS via SetProcessInformation(ProcessNetQoSPolicy)
inline constexpr uint32_t NET_PRIORITY_VERY_LOW = 0;
inline constexpr uint32_t NET_PRIORITY_LOW = 1;
inline constexpr uint32_t NET_PRIORITY_NORMAL = 2;
inline constexpr uint32_t NET_PRIORITY_HIGH = 3;
bool setProcessNetworkPriority(uint32_t pid, uint32_t priority);
// I/O monitoring (dashboard)
struct ProcessIoRates {
    uint32_t pid{0};
    std::wstring name;
    uint64_t readRateBps{0};
    uint64_t writeRateBps{0};
    uint64_t totalRead{0};
    uint64_t totalWrite{0};
};
struct SystemIoRates {
    uint64_t readRateBps{0};
    uint64_t writeRateBps{0};
    uint64_t totalRead{0};
    uint64_t totalWrite{0};
};
std::vector<ProcessIoRates> getProcessIoRates();
SystemIoRates getSystemIoRates();
// Process suspend/resume via NtSuspendProcess/NtResumeProcess
bool suspendProcessById(uint32_t pid);
bool resumeProcessById(uint32_t pid);
// CPU rate limiting via Job Objects (Windows 8+ Hard Cap)
HANDLE createCpuLimitJob(uint32_t cpuLimitPercent);
bool assignProcessToJob(HANDLE hJob, uint32_t pid);
// Power plan automation via powrprof.dll
struct PowerPlanInfo {
    GUID schemeGuid{};
    std::wstring friendlyName;
    bool isActive{false};
};
std::vector<PowerPlanInfo> getAvailablePowerPlans();
PowerPlanInfo getActivePowerPlan();
bool setActivePowerPlan(const GUID& schemeGuid);
bool isPowerPlanEqual(const GUID& a, const GUID& b);
extern const GUID POWER_HIGH_PERFORMANCE;
extern const GUID POWER_BALANCED;
extern const GUID POWER_POWER_SAVER;
extern const GUID POWER_ULTIMATE_PERFORMANCE;
// Enhanced NUMA functions
uint32_t getNumaNodeForCpu(uint32_t cpuIndex);
uint64_t getNumaNodeCpuMask(uint32_t node, uint16_t& group);
uint32_t getBestNumaNodeForWorkload();
bool pinProcessToBestNumaNode(uint32_t pid);
// Core parking control via power subsystem
bool setCoreParkingMinCores(uint32_t percent);
uint32_t getCoreParkingMinCores();
// Intelligent standby list management
bool setSystemFileCacheSize(uint64_t minBytes, uint64_t maxBytes);
bool getSystemFileCacheLimits(uint64_t& minBytes, uint64_t& maxBytes);
uint32_t getStandbyListPriority();
bool selectiveStandbyClean(uint32_t maxPriority);
bool standbyPriorityDistribution(uint32_t buckets[8]);
// Process Memory Firewall — per-process memory limits via Job Objects
struct MemoryFirewallRule {
    uint32_t pid{0};
    uint64_t maxWorkingSetBytes{0};
    uint64_t maxCommitBytes{0};
    bool killOnViolation{false};
    bool active{false};
};
bool setProcessMemoryLimit(uint32_t pid, uint64_t maxWorkingSetBytes, bool killOnViolation = false);
bool releaseProcessMemoryLimit(uint32_t pid);
void cleanupFirewallZombies();
bool quarantineMemoryLeak(uint32_t pid, uint64_t maxWorkingSetBytes);
MemoryFirewallRule getProcessMemoryFirewallRule(uint32_t pid);
// Process standby/page priority aliases
inline bool setProcessStandbyPriority(uint32_t pid, uint32_t priority) {
    return setProcessPagePriority(pid, static_cast<int>(priority));
}
// Predictive Hard Fault Management v2.0
struct HardFaultSample {
    std::chrono::steady_clock::time_point time;
    double faultsPerSec{0.0};
    double diskQueue{0.0};
    double standbyGB{0.0};
    double workingSetGB{0.0};
};
struct PredictiveHardFaultInfo {
    double currentScore{0.0};
    double predictedScore30s{0.0};
    double trendSlope{0.0};
    double recentFaultsPerSec{0.0};
    double diskQueue{0.0};
    double standbyGB{0.0};
    bool warning{false};
    bool critical{false};
    double estimatedTimeToThrashingSec{0.0};
    int sampleCount{0};
    double confidence{0.0};
    bool prefetchRecommended{false};
};
PredictiveHardFaultInfo getPredictiveHardFaultInfo();
bool prefetchProcessPages(uint32_t pid, const uint64_t* pageAddresses, size_t count);
// Efficiency Mode (EcoQoS) — Windows 10 1809+ power throttling
bool setProcessEfficiencyMode(uint32_t pid, bool enabled);
bool setProcessEfficiencyMode(HANDLE hProcess, bool enabled);
// Returns 1 if efficiency mode (EcoQoS) is enabled, 0 if disabled, -1 if unknown.
int getProcessEfficiencyMode(uint32_t pid);
// Gentle standby cleaning — clears standby in phases with disk I/O monitoring
bool gentleStandbyClean(uint64_t chunkSizeBytes = 512ULL * 1024 * 1024, int maxChunks = 4);
} // namespace RAMFlux::NtApi
