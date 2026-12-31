// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <cstdint>

namespace RAMFlux::Standby {

// Windows exposes eight standby list priorities (buckets 0..7), where bucket 0
// is the lowest priority and therefore the first candidate for eviction.
// The documented SystemMemoryListInformation command 5
// (MemoryPurgeLowPriorityStandbyList) only evicts priority 0. Selective
// cleaning of higher priorities is therefore implemented honestly as:
//   1. purge priority 0 (command 5);
//   2. for targets above 0, demote eligible idle process pages to very low
//      page priority and trim their working sets so those pages enter standby
//      at priority 0, then purge priority 0 again.
// Pages already resident in standby buckets 1..7 cannot be selectively evicted
// through a documented API; clearing them requires a full standby purge, which
// is reserved for critical pressure only.
struct StandbyPlan {
    uint8_t targetPriority{0};        // 0..7 highest bucket we try to reclaim
    bool purgePriorityZero{true};     // issue MemoryPurgeLowPriorityStandbyList (5)
    bool demoteEligibleProcesses{false}; // trim idle processes after page-priority demote
    bool fullPurge{false};            // MemoryPurgeStandbyList (4), all buckets
    uint64_t eligiblePages{0};        // sum of buckets[0..targetPriority]
    uint64_t totalPages{0};           // sum of all buckets
};

// Builds the cleaning plan from the current 8 standby buckets and the pressure
// score (0..100). Pure and deterministic for unit tests.
StandbyPlan planForPressure(int pressureScore, const uint32_t buckets[8]);

// Human-readable bucket label, e.g. "Priority 0 (lowest)".
const char* priorityLabel(uint8_t priority);

} // namespace RAMFlux::Standby
