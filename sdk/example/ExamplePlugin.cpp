// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
// Minimal RAMFlux plugin SDK example. Build with the main CMake project
// (target RamFluxExamplePlugin) or compile this file as a shared library with
// src/ on the include path. Copy the resulting DLL to <RAMFlux.exe dir>/plugins
// and sign it with the same certificate as RAMFlux.exe for production use.
#include "plugins/IPlugin.h"
#include <atomic>
#include <cstdio>
#include <string>

using RAMFlux::Plugins::IPlugin;
using RAMFlux::Plugins::IPluginContext;
using RAMFlux::Plugins::PluginInfo;

namespace {

class ExamplePlugin final : public IPlugin {
public:
    PluginInfo info() const override {
        return PluginInfo{
            "Example Plugin",
            "1.0.0",
            "Logs memory pressure metrics to the RAMFlux console",
            "RAMFlux SDK"
        };
    }

    bool initialize(IPluginContext* ctx) override {
        m_ctx = ctx;
        if(!m_ctx) return false;
        m_ctx->log("[ExamplePlugin] initialized");
        return true;
    }

    void execute() override {
        if(!m_ctx) return;
        const uint64_t freeBytes = m_ctx->getFreeMemoryBytes();
        const uint64_t standbyBytes = m_ctx->getStandbyMemoryBytes();
        const double diskQueue = m_ctx->getDiskQueueLength();
        const uint32_t processes = m_ctx->getProcessCount();
        char buf[256];
        std::snprintf(buf, sizeof(buf),
            "[ExamplePlugin] tick=%llu free=%lluMB standby=%lluMB diskQ=%.2f procs=%u",
            static_cast<unsigned long long>(++m_ticks),
            static_cast<unsigned long long>(freeBytes / (1024ULL * 1024ULL)),
            static_cast<unsigned long long>(standbyBytes / (1024ULL * 1024ULL)),
            diskQueue, processes);
        m_ctx->log(buf);
    }

    void shutdown() override {
        if(m_ctx) {
            char buf[128];
            std::snprintf(buf, sizeof(buf), "[ExamplePlugin] shutdown after %llu ticks",
                static_cast<unsigned long long>(m_ticks.load()));
            m_ctx->log(buf);
        }
        m_ctx = nullptr;
    }

private:
    IPluginContext* m_ctx{nullptr};
    std::atomic<uint64_t> m_ticks{0};
};

} // namespace

extern "C" __declspec(dllexport) RAMFlux::Plugins::IPlugin* createPlugin() {
    return new ExamplePlugin();
}

extern "C" __declspec(dllexport) void destroyPlugin(RAMFlux::Plugins::IPlugin* plugin) {
    delete plugin;
}
