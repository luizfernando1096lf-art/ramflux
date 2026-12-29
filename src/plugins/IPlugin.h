// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
namespace RAMFlux::Plugins {
struct PluginInfo {
    std::string name;
    std::string version;
    std::string description;
    std::string author;
};
class IPluginContext {
public:
    virtual ~IPluginContext() = default;
    virtual void log(const char* message) = 0;
    virtual uint64_t getFreeMemoryBytes() = 0;
    virtual uint64_t getStandbyMemoryBytes() = 0;
    virtual double getDiskQueueLength() = 0;
    virtual uint64_t getTotalPhysicalMemory() = 0;
    virtual bool setProcessPriority(uint32_t pid, uint32_t priorityClass) = 0;
    virtual bool setProcessIoPriority(uint32_t pid, uint32_t priority) = 0;
    virtual uint32_t getProcessCount() = 0;
    virtual bool getProcessInfo(uint32_t index, uint32_t& pid,
        char* name, size_t nameSize, uint64_t& workingSet) = 0;
};
class IPlugin {
public:
    virtual ~IPlugin() = default;
    virtual PluginInfo info() const = 0;
    virtual bool initialize(IPluginContext* ctx) = 0;
    virtual void execute() = 0;
    virtual void shutdown() = 0;
};
using CreatePluginFn = IPlugin* (*)();
using DestroyPluginFn = void (*)(IPlugin*);
inline constexpr const char* CREATE_PLUGIN_SYM = "createPlugin";
inline constexpr const char* DESTROY_PLUGIN_SYM = "destroyPlugin";
} // namespace RAMFlux::Plugins
