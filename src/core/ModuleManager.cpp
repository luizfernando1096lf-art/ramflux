// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "ModuleManager.h"
#include <algorithm>
#include "core/Logger.h"
#include "shared/StartupMarker.h"
namespace RAMFlux::Core {
ModuleManager::ModuleManager() { m_modules.reserve(32); }
void ModuleManager::registerModule(std::unique_ptr<IModule> module) {
if(!module) return;
    std::lock_guard<std::mutex> lock(m_mutex);
    if(m_initialized.load(std::memory_order_acquire)) return;
    m_modules.push_back(std::move(module));
}
bool ModuleManager::initializeAll() {
    std::vector<IModule*> snapshot;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        snapshot.reserve(m_modules.size());
        for(const auto& mod : m_modules) snapshot.push_back(mod.get());
    }
    bool allSuccess = true;
    for(auto* mod : snapshot) {
        std::string initTag = "init: " + mod->name();
        RAMFlux::markStartup(initTag.c_str());
        try {
            if(!mod->initialize()) {
                Logger::instance().error(std::string("Failed to initialize module: ") + mod->name());
                allSuccess = false;
            }
        } catch(const std::exception& e) {
            Logger::instance().error(std::string("[ModuleManager] Initialize exception for ") + mod->name() + ": " + e.what());
            allSuccess = false;
        } catch(...) {
            Logger::instance().error(std::string("[ModuleManager] Unknown initialize exception for ") + mod->name());
            allSuccess = false;
        }
    }
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_initialized.store(true, std::memory_order_release);
    }
    return allSuccess;
}
void ModuleManager::shutdownAll() {
    std::vector<IModule*> snapshot;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        snapshot.reserve(m_modules.size());
        for(const auto& mod : m_modules) snapshot.push_back(mod.get());
    }
    for(auto it = snapshot.rbegin(); it != snapshot.rend(); ++it) {
        try { (*it)->shutdown(); }
        catch(const std::exception& e) {
            Logger::instance().error(std::string("[ModuleManager] Shutdown error for ") + (*it)->name() + ": " + e.what());
        }
        catch(...) {
            Logger::instance().error(std::string("[ModuleManager] Unknown shutdown error for ") + (*it)->name());
        }
    }
}
IModule* ModuleManager::getModule(const std::string& name) const {    std::lock_guard<std::mutex> lock(m_mutex);    auto it = std::find_if(m_modules.begin(), m_modules.end(),        [&name](const auto& mod) {
return mod->name() == name; }
);
    return (it != m_modules.end()) ? it->get() : nullptr;
}} // namespace RAMFlux::Core


