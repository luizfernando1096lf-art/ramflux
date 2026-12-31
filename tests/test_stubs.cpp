// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
// Link-time fakes for the NtApi/ProcessCache symbols referenced by the
// compiled units in RAMFluxTests (MemoryQoS, TransactionJournal, ...).
// Tests drive these fakes through TestFakePlatform.h.
#include "ntapi/FluxNTAPI.h"
#include "process/ProcessCache.h"
#include "TestFakePlatform.h"
#include <algorithm>
#include <mutex>
#include <unordered_map>

namespace RAMFlux::TestFake {
namespace {
std::mutex& fakeMutex() {
    static std::mutex m;
    return m;
}
std::unordered_map<uint32_t, FakeProcess>& fakeProcesses() {
    static std::unordered_map<uint32_t, FakeProcess> p;
    return p;
}
Failures& fakeFailures() {
    static Failures f;
    return f;
}
} // namespace

void reset() {
    std::lock_guard<std::mutex> lock(fakeMutex());
    fakeProcesses().clear();
    fakeFailures() = Failures{};
}

void addProcess(const FakeProcess& p) {
    std::lock_guard<std::mutex> lock(fakeMutex());
    fakeProcesses()[p.pid] = p;
}

bool updateProcess(uint32_t pid, const FakeProcess& p) {
    std::lock_guard<std::mutex> lock(fakeMutex());
    auto it = fakeProcesses().find(pid);
    if(it == fakeProcesses().end()) return false;
    FakeProcess updated = p;
    updated.pid = pid;
    it->second = updated;
    return true;
}

FakeProcess getProcess(uint32_t pid) {
    std::lock_guard<std::mutex> lock(fakeMutex());
    auto it = fakeProcesses().find(pid);
    return it == fakeProcesses().end() ? FakeProcess{} : it->second;
}

std::vector<FakeProcess> allProcesses() {
    std::lock_guard<std::mutex> lock(fakeMutex());
    std::vector<FakeProcess> out;
    out.reserve(fakeProcesses().size());
    for(const auto& [pid, p] : fakeProcesses()) {
        (void)pid;
        out.push_back(p);
    }
    return out;
}

void setFailures(const Failures& f) {
    std::lock_guard<std::mutex> lock(fakeMutex());
    fakeFailures() = f;
}

Failures failures() {
    std::lock_guard<std::mutex> lock(fakeMutex());
    return fakeFailures();
}

} // namespace RAMFlux::TestFake

namespace RAMFlux::NtApi {
using namespace RAMFlux::TestFake;

MemoryFirewallRule getProcessMemoryFirewallRule(uint32_t pid) {
    const auto p = getProcess(pid);
    MemoryFirewallRule r;
    if(p.pid == pid && p.alive && p.firewallActive) {
        r.pid = pid;
        r.maxWorkingSetBytes = p.firewallLimit;
        r.killOnViolation = p.firewallKill;
        r.active = true;
    }
    return r;
}
bool setProcessMemoryLimit(uint32_t pid, uint64_t maxWorkingSetBytes, bool killOnViolation) {
    if(failures().setFirewall) return false;
    auto p = getProcess(pid);
    if(p.pid != pid || !p.alive) return false;
    p.firewallActive = true;
    p.firewallLimit = maxWorkingSetBytes;
    p.firewallKill = killOnViolation;
    return updateProcess(pid, p);
}
bool releaseProcessMemoryLimit(uint32_t pid) {
    if(failures().releaseFirewall) return false;
    auto p = getProcess(pid);
    if(p.pid != pid) return true;
    p.firewallActive = false;
    p.firewallLimit = 0;
    p.firewallKill = false;
    updateProcess(pid, p);
    return true;
}
int getProcessPagePriority(uint32_t pid) {
    if(failures().getPageInvalid) return -1;
    const auto p = getProcess(pid);
    if(p.pid != pid || !p.alive) return -1;
    return p.pagePriority;
}
bool setProcessPagePriority(uint32_t pid, int priority) {
    if(failures().setPage) return false;
    auto p = getProcess(pid);
    if(p.pid != pid || !p.alive) return false;
    p.pagePriority = priority;
    return updateProcess(pid, p);
}
bool setProcessPagePriority(HANDLE, int) { return false; }
int getProcessIoPriority(uint32_t pid) {
    if(failures().getIoInvalid) return -1;
    const auto p = getProcess(pid);
    if(p.pid != pid || !p.alive) return -1;
    return p.ioPriority;
}
bool setProcessIoPriority(uint32_t pid, uint32_t priority) {
    if(failures().setIo) return false;
    auto p = getProcess(pid);
    if(p.pid != pid || !p.alive) return false;
    p.ioPriority = static_cast<int>(priority);
    return updateProcess(pid, p);
}
bool setProcessIoPriority(HANDLE, uint32_t) { return false; }
int getProcessEfficiencyMode(uint32_t pid) {
    const auto p = getProcess(pid);
    if(p.pid != pid || !p.alive) return -1;
    return p.efficiency ? 1 : 0;
}
bool setProcessEfficiencyMode(uint32_t pid, bool enabled) {
    if(failures().setEfficiency) return false;
    auto p = getProcess(pid);
    if(p.pid != pid || !p.alive) return false;
    p.efficiency = enabled;
    return updateProcess(pid, p);
}
bool isProcessRunning(uint32_t pid) {
    const auto p = getProcess(pid);
    return p.pid == pid && p.alive;
}
bool setSystemFileCacheSize(uint64_t, uint64_t) { return false; }
bool setCoreParkingMinCores(uint32_t) { return false; }

} // namespace RAMFlux::NtApi

namespace RAMFlux::Process {

ProcessCache& ProcessCache::instance() {
    static ProcessCache cache;
    return cache;
}

std::vector<ProcessEntry> ProcessCache::processes() const {
    std::vector<ProcessEntry> out;
    for(const auto& p : TestFake::allProcesses()) {
        if(!p.alive) continue;
        ProcessEntry e;
        e.pid = p.pid;
        e.name = p.name;
        e.workingSet = p.workingSet;
        e.privateUsage = p.privateUsage;
        e.peakWorkingSet = p.workingSet;
        e.lastWsChangeTime = std::chrono::steady_clock::now();
        out.push_back(std::move(e));
    }
    return out;
}

} // namespace RAMFlux::Process
