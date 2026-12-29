// SPDX-License-Identifier: MIT
// Copyright (C) 2025 RAMFlux Technologies
#pragma once
#include <string>

namespace RAMFlux::Helper {

enum class Command {
    Ping,
    Standby,
    Modified,
    WorkingSet,
    Combined,
    FileCache,
    Defrag,
    TrimAll,
};

bool isHelperRunning();
bool sendCommand(Command cmd);
bool trimProcess(uint32_t pid);
bool launchHelper();
std::string lastError();

} // namespace RAMFlux::Helper
