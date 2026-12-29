// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <cstddef>
#include <cstdint>

namespace RAMFlux::Dedup {

// The dedup module is currently a detection-only scanner. Real cross-process
// copy-on-write page combining (VirtualAlloc2 + MEM_WRITE_WATCH + shareable
// memory / kernel support) is not implemented yet (planned for v3.0).
// Keep this constant false and do not let UI/logs claim reclaimed memory.
inline constexpr bool REAL_COW_DEDUP_IMPLEMENTED = false;

inline constexpr uint64_t DEDUP_PAGE_SIZE = 4096;

// Upper-bound estimate for a group of `pageCount` identical pages: if all of
// them were shared as one physical page, at most (pageCount - 1) pages would
// be saved. This is a potential estimate from sampled pages, not memory that
// RAMFlux has actually shared or reclaimed.
inline constexpr uint64_t groupPotentialSavingsBytes(size_t pageCount) {
    return pageCount > 1
        ? static_cast<uint64_t>(pageCount - 1) * DEDUP_PAGE_SIZE
        : 0;
}

} // namespace RAMFlux::Dedup
