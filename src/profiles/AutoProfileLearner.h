// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace RAMFlux::Profiles {

struct WorkingSetSample {
    uint32_t pid{0};
    std::string exeName;
    uint64_t workingSetBytes{0};
};

struct LearnedProfile {
    std::string exeName;
    uint32_t totalExecutions{0};
    uint32_t qualifyingExecutions{0};
    uint64_t lastAvgWorkingSet{0};
    uint64_t peakWorkingSet{0};
    bool autoRuleCreated{false};
};

// Auto-learned per-executable profiles. A process is considered a background
// memory hog once it completed at least three executions whose average working
// set exceeded 1 GB and whose peak exceeded 2 GB. Protected system processes
// are never tracked. The class is intentionally free of Windows API calls so
// the decision logic can be unit-tested deterministically.
class AutoProfileLearner {
public:
    static constexpr uint64_t MIN_AVG_WORKING_SET_BYTES = 1024ULL * 1024 * 1024;
    static constexpr uint64_t MIN_PEAK_WORKING_SET_BYTES = 2ULL * 1024 * 1024 * 1024;
    static constexpr uint32_t MIN_QUALIFYING_EXECUTIONS = 3;
    static constexpr uint32_t MAX_EXECUTION_SAMPLES = 4096;

    AutoProfileLearner() = default;

    // Feeds one observation round. Processes that disappeared since the last
    // round are finalized as completed executions; live processes accumulate
    // samples. Returns true when persisted profile state changed.
    bool observe(const std::vector<WorkingSetSample>& samples);

    // Exes that just crossed the learning threshold and still need a rule.
    std::vector<std::string> takeNewlyLearned();

    std::vector<LearnedProfile> profiles() const;
    const LearnedProfile* find(const std::string& exeName) const;
    bool isEmpty() const { return m_profiles.empty(); }

    // Persistence is isolated in QSettings (RAMFlux/RAMFlux) under
    // "learnedProfiles" so it never touches exported user configuration keys.
    bool load();
    bool save() const;
    void clear();

    static bool isProtectedProcess(const std::string& exeName);
    static std::string normalizeExeName(const std::string& exeName);

private:
    struct ActiveRun {
        std::string exeName;
        uint64_t samples{0};
        uint64_t sumWorkingSet{0};
        uint64_t peakWorkingSet{0};
    };
    void finalizeRun(const ActiveRun& run);
    bool recordExecution(const std::string& exeName, uint64_t avgWorkingSet, uint64_t peakWorkingSet);

    std::unordered_map<uint32_t, ActiveRun> m_active;
    std::map<std::string, LearnedProfile> m_profiles; // keyed by lowercase exe
    std::set<std::string> m_pendingLearned;
};

} // namespace RAMFlux::Profiles
