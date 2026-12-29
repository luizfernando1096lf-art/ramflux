// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
// Minimal link-time stubs for the NtApi/ProcessCache symbols referenced by
// MemoryQoS.cpp. The persistence tests never call enforce(), so these stubs
// only need to keep the linker happy and return safe "nothing applied" values.
#include "ntapi/FluxNTAPI.h"
#include "process/ProcessCache.h"

namespace RAMFlux::NtApi {

MemoryFirewallRule getProcessMemoryFirewallRule(uint32_t) { return {}; }
bool setProcessMemoryLimit(uint32_t, uint64_t, bool) { return false; }
bool releaseProcessMemoryLimit(uint32_t) { return false; }
int getProcessPagePriority(uint32_t) { return -1; }
bool setProcessPagePriority(uint32_t, int) { return false; }
int getProcessIoPriority(uint32_t) { return -1; }
bool setProcessIoPriority(uint32_t, uint32_t) { return false; }
bool setProcessEfficiencyMode(uint32_t, bool) { return false; }
bool isProcessRunning(uint32_t) { return false; }

} // namespace RAMFlux::NtApi

namespace RAMFlux::Process {

ProcessCache& ProcessCache::instance() {
    static ProcessCache cache;
    return cache;
}

std::vector<ProcessEntry> ProcessCache::processes() const {
    return {};
}

} // namespace RAMFlux::Process
