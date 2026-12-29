// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "FluxCore.h"
#include "Logger.h"
#include "shared/StartupMarker.h"
namespace RAMFlux::Core {
FluxCore& FluxCore::instance() {    static FluxCore core;
    return core;
}
bool FluxCore::bootstrap() {    Logger::instance().info(std::string("[FluxCore] Bootstrapping RAMFlux v") + Constants::APP_VERSION);
    RAMFlux::markStartup("bootstrap: starting EventBus");
    EventBus::instance().start();
    RAMFlux::markStartup("bootstrap: initializing all modules");
bool ok = m_moduleManager.initializeAll();
    if(ok) {        Logger::instance().info("[FluxCore] All modules initialized successfully");    } else {
        Logger::instance().error("[FluxCore] Module initialization failed — stopping EventBus");
        EventBus::instance().stop();
    }
    RAMFlux::markStartup("bootstrap: done");
return ok;
}
void FluxCore::shutdown() {    Logger::instance().info("[FluxCore] Shutting down...");
    m_moduleManager.shutdownAll();
    EventBus::instance().stop();
    Logger::instance().info("[FluxCore] Shutdown complete");
}
ModuleManager& FluxCore::moduleManager() {
return m_moduleManager;
}
EventBus& FluxCore::eventBus() {
return EventBus::instance();
}} // namespace RAMFlux::Core


