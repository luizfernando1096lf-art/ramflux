// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <functional>
#include <map>
#include <mutex>
#include <unordered_set>
#include <vector>
#include <cstdint>
#include <queue>
#include <thread>
#include <condition_variable>
#include <atomic>
#include <string>
#include <stop_token>
#include "shared/Constants.h"
namespace RAMFlux::Core {
using EventCallback = std::function<void()>;
    class EventBus {
public:
    static EventBus& instance();
uint64_t subscribe(Constants::EventType type, EventCallback callback);
bool unsubscribe(Constants::EventType type, uint64_t id);
uint64_t subscribeWildcard(const std::string& pattern, EventCallback callback);
bool unsubscribeWildcard(uint64_t id);
void post(Constants::EventType type);
void start();
void stop();
    private:
    EventBus() = default;    ~EventBus();
    EventBus(const EventBus&) = delete;    EventBus& operator=(const EventBus&) = delete;
    void dispatchLoop(std::stop_token stopToken);
    bool matchWildcard(const std::string& pattern, const std::string& name) const;
    struct Subscriber {        uint64_t id;        EventCallback callback;    };
    struct WildcardSub {        uint64_t id;        std::string pattern;        EventCallback callback;    };
std::map<Constants::EventType, std::vector<Subscriber>> m_subscribers;
std::mutex m_mutex;
uint64_t m_nextId{1};
    std::vector<WildcardSub> m_wildcardSubs;
    std::unordered_set<uint64_t> m_activeIds;
    std::queue<std::pair<Constants::EventType, std::pair<uint64_t, EventCallback>>> m_workQueue;
    std::mutex m_queueMutex;
    std::condition_variable m_cv;
    std::jthread m_dispatchThread;
    std::mutex m_startMutex;
};
} // namespace RAMFlux::Core
