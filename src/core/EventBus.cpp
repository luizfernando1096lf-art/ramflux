// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "EventBus.h"
#include "Logger.h"
#include <algorithm>
namespace RAMFlux::Core {
EventBus& EventBus::instance() {
    Logger::instance();
    static EventBus instance;
    return instance;
}
EventBus::~EventBus() {
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        std::queue<std::pair<Constants::EventType, std::pair<uint64_t, EventCallback>>> empty;
        std::swap(m_workQueue, empty);
    }
    stop();
}
void EventBus::start() {
    std::lock_guard<std::mutex> lock(m_startMutex);
    if(m_dispatchThread.joinable()) return;
    m_dispatchThread = std::jthread(&EventBus::dispatchLoop, this);
}
void EventBus::stop() {
    std::lock_guard<std::mutex> lock(m_startMutex);
    if(!m_dispatchThread.joinable()) return;
    m_dispatchThread.request_stop();
    m_cv.notify_all();
    m_dispatchThread.join();
    std::lock_guard<std::mutex> qlock(m_queueMutex);
    while(!m_workQueue.empty()) m_workQueue.pop();
}
uint64_t EventBus::subscribe(Constants::EventType type, EventCallback callback) {    std::lock_guard<std::mutex> lock(m_mutex);
uint64_t id = m_nextId++;    m_subscribers[type].push_back({id, std::move(callback)});
    m_activeIds.insert(id);
    return id;
}
bool EventBus::unsubscribe(Constants::EventType type, uint64_t id) {    std::lock_guard<std::mutex> lock(m_mutex);
    m_activeIds.erase(id);
    auto it = m_subscribers.find(type);
    if(it != m_subscribers.end()) {        auto& vec = it->second;
        for(auto vit = vec.begin(); vit != vec.end(); ++vit) {
            if(vit->id == id) { vec.erase(vit); return true; }
        }
    }
return false;
}
uint64_t EventBus::subscribeWildcard(const std::string& pattern, EventCallback callback) {    std::lock_guard<std::mutex> lock(m_mutex);
uint64_t id = m_nextId++;    m_wildcardSubs.push_back({id, pattern, std::move(callback)});
    m_activeIds.insert(id);
    return id;
}
bool EventBus::unsubscribeWildcard(uint64_t id) {    std::lock_guard<std::mutex> lock(m_mutex);
    m_activeIds.erase(id);
    for(auto it = m_wildcardSubs.begin(); it != m_wildcardSubs.end(); ++it) {
        if(it->id == id) { m_wildcardSubs.erase(it); return true; }
    }
return false;
}
bool EventBus::matchWildcard(const std::string& pattern, const std::string& name) const {
    size_t star = pattern.find('*');
    if(star == std::string::npos) return pattern == name;
    if(star == 0) {
        std::string suffix = pattern.substr(1);
        if(suffix.empty()) return true;
        return name.size() >= suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0;
    }
    std::string prefix = pattern.substr(0, star);
    if(name.size() < prefix.size() || name.compare(0, prefix.size(), prefix) != 0) return false;
    if(star + 1 >= pattern.size()) return true;
    std::string suffix = pattern.substr(star + 1);
    return name.size() >= suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0;
}
void EventBus::post(Constants::EventType type) {    std::vector<std::pair<uint64_t, EventCallback>> callbacks;    int typeIdx = static_cast<int>(type);    {        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_subscribers.find(type);
        if(it != m_subscribers.end()) {
            for(const auto& sub : it->second) {                callbacks.push_back({sub.id, sub.callback});            }        }
        int maxType = sizeof(Constants::EventTypeNames)/sizeof(Constants::EventTypeNames[0]);
        if(!m_wildcardSubs.empty() && typeIdx >= 0 && typeIdx < maxType) {
            const std::string& typeName = Constants::EventTypeNames[typeIdx];
            for(const auto& wsub : m_wildcardSubs) {
                if(matchWildcard(wsub.pattern, typeName)) {                    callbacks.push_back({wsub.id, wsub.callback});                }
            }
        }
    }
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        static constexpr size_t MAX_QUEUE = 1000;
        for(auto& cb : callbacks) {
            if(m_workQueue.size() >= MAX_QUEUE) m_workQueue.pop();
            m_workQueue.push({type, std::move(cb)});
        }
    }
    m_cv.notify_all();
}
void EventBus::dispatchLoop(std::stop_token stopToken) {
    while(!stopToken.stop_requested()) {
        std::pair<Constants::EventType, std::pair<uint64_t, EventCallback>> work;
        {
            std::unique_lock<std::mutex> lock(m_queueMutex);
            m_cv.wait(lock, [this, &stopToken]{ return !m_workQueue.empty() || stopToken.stop_requested(); });
            if(stopToken.stop_requested()) break;
            work = std::move(m_workQueue.front());
            m_workQueue.pop();
        }
        bool stillActive;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            stillActive = m_activeIds.count(work.second.first) != 0;
        }
        if(!stillActive) continue;
        if(work.second.second) {
            try { work.second.second(); }
            catch(const std::exception& e) {
                Logger::instance().error(std::string("[EventBus] Exception in handler: ") + e.what());
            }
            catch(...) {
                Logger::instance().error("[EventBus] Unknown exception in handler");
            }
        }
    }
}} // namespace RAMFlux::Core
