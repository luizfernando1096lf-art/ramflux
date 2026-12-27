// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "FluxTelemetry.h"
#include "core/EventBus.h"
#include "core/FluxCore.h"
#include "optimizer/FluxOptimizer.h"
#include "shared/Constants.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>
#include "core/Logger.h"
#include <exception>
namespace RAMFlux::Telemetry {
using RAMFlux::Core::Logger;

// Single source of truth for the pressure score: the calibrated formula in
// FluxOptimizer. Previously the snapshot carried raw memoryLoad while every
// other consumer (scheduler, docs, thresholds) used the calibrated score, so
// the UI/CLI reported a different number than the one driving decisions.
static void applyCalibratedPressure(MemorySnapshot& snap) {
    auto* optimizer = dynamic_cast<RAMFlux::Optimizer::FluxOptimizer*>(
        RAMFlux::Core::FluxCore::instance().moduleManager().getModule("FluxOptimizer"));
    if(!optimizer) return;
    double score = optimizer->calculatePressureScore(snap);
    snap.pressureScore = static_cast<uint64_t>(std::llround(std::clamp(score, 0.0, 100.0)));
}

// PressureHigh/Critical must use the same boundaries as
// FluxOptimizer::evaluatePressure (<=25 Idle, <=50 Normal, <=75 High, else Critical).
static bool isCriticalPressure(const MemorySnapshot& s) {
    return s.pressureScore >= static_cast<uint64_t>(Constants::PRESSURE_CRITICAL_MIN);
}
static bool isHighPressure(const MemorySnapshot& s) {
    return s.pressureScore > static_cast<uint64_t>(Constants::PRESSURE_NORMAL_MAX);
}

FluxTelemetry::FluxTelemetry()
    : m_collector(std::make_unique<MemoryCollector>()) {}

FluxTelemetry::~FluxTelemetry() {
    shutdown();
}

bool FluxTelemetry::initialize() {
    Logger::instance().info("[FluxTelemetry] Initializing event-driven telemetry...");

    HANDLE hReq = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE hLow = CreateMemoryResourceNotification(LowMemoryResourceNotification);
    if (!hReq || !hLow) {
        Logger::instance().error("[FluxTelemetry] Failed to create event handles");
        if(hReq) CloseHandle(hReq);
        if(hLow) CloseHandle(hLow);
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(m_handleMutex);
        m_collectionRequest.store(hReq, std::memory_order_release);
        m_memoryLowEvent.store(hLow, std::memory_order_release);
    }

    m_running = true;
    m_thread = std::thread(&FluxTelemetry::collectionLoop, this);

    Logger::instance().info("[FluxTelemetry] Event-driven telemetry started");
    return true;
}

void FluxTelemetry::shutdown() {
    if (m_running.exchange(false)) {
        HANDLE h = m_collectionRequest.load(std::memory_order_acquire);
        if (h) SetEvent(h);
        if (m_thread.joinable()) m_thread.join();
    }
    {
        std::lock_guard<std::mutex> lock(m_handleMutex);
        HANDLE h = m_collectionRequest.exchange(nullptr, std::memory_order_acq_rel);
        if (h) CloseHandle(h);
        h = m_memoryLowEvent.exchange(nullptr, std::memory_order_acq_rel);
        if (h) CloseHandle(h);
    }
    Logger::instance().info("[FluxTelemetry] Shutdown complete");
}

std::string FluxTelemetry::name() const {
    return "FluxTelemetry";
}

void FluxTelemetry::collectionLoop() {
    // Do first collection immediately
    {
        try {
            auto snapshot = m_collector->collect();
            applyCalibratedPressure(snapshot);
            {
                std::lock_guard<std::mutex> lock(m_snapshotMutex);
                m_lastSnapshot = snapshot;
            }
            Core::EventBus::instance().post(Constants::EventType::MemoryUpdated);
            if (isCriticalPressure(snapshot))
                Core::EventBus::instance().post(Constants::EventType::PressureCritical);
            else if (isHighPressure(snapshot))
                Core::EventBus::instance().post(Constants::EventType::PressureHigh);
        } catch (const std::exception& e) {
            Logger::instance().error(std::string("[FluxTelemetry] First collection error: ") + e.what());
        } catch (...) {
            Logger::instance().error("[FluxTelemetry] First collection unknown error");
        }
    }

    while (m_running) {
        int waitMs = m_pollingIntervalMs.load();
        {
            std::lock_guard<std::mutex> lock(m_snapshotMutex);
            auto p = m_lastSnapshot.pressureScore;
            if(p >= static_cast<uint64_t>(Constants::PRESSURE_CRITICAL_MIN))
                waitMs = (std::min)(waitMs, 1000);
            else if(p > static_cast<uint64_t>(Constants::PRESSURE_NORMAL_MAX))
                waitMs = (std::min)(waitMs, 2000);
            else if(p > static_cast<uint64_t>(Constants::PRESSURE_IDLE_MAX))
                waitMs = (std::min)(waitMs, 5000);
        }
        waitMs = (std::max)((std::min)(waitMs, 10000), 1000);

        HANDLE hReq = m_collectionRequest.load(std::memory_order_acquire);
        HANDLE hLow = m_memoryLowEvent.load(std::memory_order_acquire);
        if (!hReq || !hLow) break;
        HANDLE handles[] = { hReq, hLow };
        DWORD result = WaitForMultipleObjects(2, handles, FALSE, waitMs);

        if (!m_running) break;

        // Clear the request BEFORE collecting so a request arriving during collection is not lost.
        if (result == WAIT_OBJECT_0) {
            HANDLE hReqReset = m_collectionRequest.load(std::memory_order_acquire);
            if (hReqReset) ResetEvent(hReqReset);
        }

        if (result != WAIT_FAILED && result != WAIT_ABANDONED_0) {
            try {
                auto snapshot = m_collector->collect();
                applyCalibratedPressure(snapshot);
                {
                    std::lock_guard<std::mutex> lock(m_snapshotMutex);
                    m_lastSnapshot = snapshot;
                }
                Core::EventBus::instance().post(Constants::EventType::MemoryUpdated);

                if (isCriticalPressure(snapshot))
                    Core::EventBus::instance().post(Constants::EventType::PressureCritical);
                else if (isHighPressure(snapshot))
                    Core::EventBus::instance().post(Constants::EventType::PressureHigh);
            } catch (const std::exception& e) {
                Logger::instance().error(std::string("[FluxTelemetry] Error: ") + e.what());
            } catch (...) {
                Logger::instance().error("[FluxTelemetry] Unknown error");
            }
        }

        if (result == WAIT_OBJECT_0 + 1) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
    }
}

MemorySnapshot FluxTelemetry::lastSnapshot() const {
    std::lock_guard<std::mutex> lock(m_snapshotMutex);
    return m_lastSnapshot;
}

void FluxTelemetry::setPollingInterval(int ms) {
    m_pollingIntervalMs.store((std::max)(1000, ms));
}

void FluxTelemetry::requestCollection() {
    std::lock_guard<std::mutex> lock(m_handleMutex);
    HANDLE h = m_collectionRequest.load(std::memory_order_acquire);
    if (h) SetEvent(h);
}
} // namespace RAMFlux::Telemetry 