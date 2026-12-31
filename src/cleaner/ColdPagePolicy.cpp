// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "cleaner/ColdPagePolicy.h"

namespace RAMFlux::Cleaner {

double coldPageRatio(uint64_t coldPageBytes, uint64_t workingSet) {
    if(workingSet == 0) return 0.0;
    const double ratio = static_cast<double>(coldPageBytes) / static_cast<double>(workingSet);
    return ratio > 1.0 ? 1.0 : ratio;
}

ColdPageDecision evaluateColdPage(const ColdPageInput& in, int idleThresholdSeconds) {
    ColdPageDecision d;
    d.coldRatio = coldPageRatio(in.coldPageBytes, in.workingSet);
    if(in.isSelf) {
        d.reason = "self";
        return d;
    }
    if(in.isCritical) {
        d.reason = "critical";
        return d;
    }
    if(in.workingSet < COLD_PAGE_MIN_WORKING_SET_BYTES) {
        d.reason = "working_set_below_min";
        return d;
    }
    if(!in.hasKnownAge) {
        d.reason = "unknown_age";
        return d;
    }
    if(in.idleSeconds < static_cast<double>(idleThresholdSeconds)) {
        d.reason = "not_idle";
        return d;
    }
    if(in.totalSnapshotPages == 0 || in.coldPageBytes == 0) {
        d.reason = "no_cold_data";
        return d;
    }
    if(d.coldRatio < COLD_PAGE_MIN_RATIO) {
        d.reason = "cold_ratio_below_min";
        return d;
    }
    d.eligible = true;
    d.reason = "eligible";
    return d;
}

} // namespace RAMFlux::Cleaner
