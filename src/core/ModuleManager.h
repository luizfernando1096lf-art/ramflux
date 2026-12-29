// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>
#include "IModule.h"
namespace RAMFlux::Core {
class ModuleManager {
public:
    ModuleManager();
    void registerModule(std::unique_ptr<IModule> module);
bool initializeAll();
void shutdownAll();    IModule* getModule(const std::string& name) const;
    private:
    mutable std::mutex m_mutex;
    std::vector<std::unique_ptr<IModule>> m_modules;
    std::atomic<bool> m_initialized{false};
};
} // namespace RAMFlux::Core


