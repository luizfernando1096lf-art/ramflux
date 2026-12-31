// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <cstdint>

namespace RAMFlux::Cleaner {

// Pure cold-page eligibility policy used by FluxCleaner::trimColdPages().
//
// Honesty note: Windows' OfferVirtualMemory() has no process-handle parameter
// and operates only on the calling process's own address space; the owner must
// later call ReclaimVirtualMemory(). It therefore cannot be used on arbitrary
// third-party processes (doing so is impossible without target cooperation and
// could discard data). For other processes RAMFlux uses the documented
// equivalent: lower the target's memory priority (memory-priority very low via
// SetProcessInformation(ProcessMemoryPriority)) before trimming its working set,
// so cold pages land on the low-priority standby list and are evicted first.
struct ColdPageInput {
    uint64_t workingSet{0};
    uint64_t coldPageBytes{0};
    uint64_t totalSnapshotPages{0};
    double idleSeconds{0.0};
    bool hasKnownAge{true};
    bool isSelf{false};
    bool isCritical{false};
};

struct ColdPageDecision {
    bool eligible{false};
    double coldRatio{0.0};
    const char* reason{"eligible"};
};

inline constexpr uint64_t COLD_PAGE_MIN_WORKING_SET_BYTES = 100ULL * 1024 * 1024;
inline constexpr double COLD_PAGE_MIN_RATIO = 0.30;

double coldPageRatio(uint64_t coldPageBytes, uint64_t workingSet);
ColdPageDecision evaluateColdPage(const ColdPageInput& in, int idleThresholdSeconds);

} // namespace RAMFlux::Cleaner
