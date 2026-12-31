// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace RAMFlux::TestFake {

struct FakeProcess {
    uint32_t pid{0};
    std::wstring name;
    uint64_t workingSet{0};
    uint64_t privateUsage{0};
    int pagePriority{5};
    int ioPriority{2};
    bool efficiency{false};
    bool firewallActive{false};
    uint64_t firewallLimit{0};
    bool firewallKill{false};
    bool alive{true};
};

struct Failures {
    bool setPage{false};
    bool getPageInvalid{false};
    bool setIo{false};
    bool getIoInvalid{false};
    bool setEfficiency{false};
    bool setFirewall{false};
    bool releaseFirewall{false};
};

void reset();
void addProcess(const FakeProcess& p);
bool updateProcess(uint32_t pid, const FakeProcess& p);
FakeProcess getProcess(uint32_t pid);
std::vector<FakeProcess> allProcesses();
void setFailures(const Failures& f);
Failures failures();

} // namespace RAMFlux::TestFake
