// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <atomic>
#include <mutex>
#include <thread>
#include <memory>
#include <windows.h>
#include "core/IModule.h"
#include "MemoryCollector.h"
#include "MemorySnapshot.h"
namespace RAMFlux::Telemetry {
class FluxTelemetry : public Core::IModule {
public:
    FluxTelemetry();    ~FluxTelemetry() override;
    bool initialize() override;
    void shutdown() override;
    std::string name() const override;    MemorySnapshot lastSnapshot() const;
    void setPollingInterval(int ms);
    void requestCollection();
    private:
    void collectionLoop();
    std::unique_ptr<MemoryCollector> m_collector;
    std::thread m_thread;    mutable std::mutex m_snapshotMutex;    MemorySnapshot m_lastSnapshot;
    std::atomic<bool> m_running{    false};
    std::atomic<int> m_pollingIntervalMs{    10000};
    std::atomic<HANDLE> m_collectionRequest{    nullptr};
    std::atomic<HANDLE> m_memoryLowEvent{    nullptr};
    mutable std::mutex m_handleMutex;
};
} // namespace RAMFlux::Telemetry