// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "StandbyPriorityPolicy.h"
#include <algorithm>

namespace RAMFlux::Standby {

StandbyPlan planForPressure(int pressureScore, const uint32_t buckets[8]) {
    const int pressure = std::clamp(pressureScore, 0, 100);
    StandbyPlan plan;
    if(pressure < 50) {
        plan.targetPriority = 0;
        plan.demoteEligibleProcesses = false;
        plan.fullPurge = false;
    } else if(pressure < 75) {
        plan.targetPriority = 2;
        plan.demoteEligibleProcesses = true;
        plan.fullPurge = false;
    } else if(pressure < 90) {
        plan.targetPriority = 5;
        plan.demoteEligibleProcesses = true;
        plan.fullPurge = false;
    } else {
        plan.targetPriority = 7;
        plan.demoteEligibleProcesses = true;
        plan.fullPurge = true;
    }
    plan.purgePriorityZero = true;
    if(buckets) {
        for(uint8_t i = 0; i < 8; ++i) {
            plan.totalPages += buckets[i];
            if(i <= plan.targetPriority) plan.eligiblePages += buckets[i];
        }
    }
    return plan;
}

const char* priorityLabel(uint8_t priority) {
    switch(priority) {
        case 0: return "Priority 0 (lowest)";
        case 1: return "Priority 1";
        case 2: return "Priority 2";
        case 3: return "Priority 3";
        case 4: return "Priority 4";
        case 5: return "Priority 5";
        case 6: return "Priority 6";
        case 7: return "Priority 7 (highest)";
        default: return "Priority ?";
    }
}

} // namespace RAMFlux::Standby
