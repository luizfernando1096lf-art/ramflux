// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include "IPlugin.h"
#include "core/IModule.h"
#include <atomic>
#include <memory>
#include <mutex>
#include <future>
#include <string>
#include <vector>
#include <windows.h>
namespace RAMFlux::Plugins {
struct LoadedPlugin {
    HMODULE dll{nullptr};
    IPlugin* instance{nullptr};
    DestroyPluginFn destroyFn{nullptr};
    std::string filePath;
    PluginInfo info;
};
class PluginManager : public Core::IModule {
public:
    PluginManager();
    ~PluginManager() override;
    std::string name() const override;
    bool initialize() override;
    void shutdown() override;
    void loadPlugin(const std::string& path);
    void unloadAll();
    void executeAll();
    void setEnabled(bool enabled);
    bool isEnabled() const;
    int pluginCount() const;
    const std::vector<LoadedPlugin>& plugins() const;
    static constexpr int PLUGIN_TIMEOUT_MS = 5000;
    static constexpr int PLUGIN_WARN_MS = 500;
private:
    std::vector<LoadedPlugin> m_plugins;
    mutable std::mutex m_pluginsMutex;
    std::vector<std::future<void>> m_pending;
    mutable std::mutex m_pendingMtx;
    std::string m_pluginDir;
    std::unique_ptr<class PluginContextImpl> m_ctx;
    std::atomic<bool> m_enabled{true};
    std::atomic<bool> m_unloading{false};
};
} // namespace RAMFlux::Plugins
