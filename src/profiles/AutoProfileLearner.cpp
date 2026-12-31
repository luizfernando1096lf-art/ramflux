// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "AutoProfileLearner.h"
#include "shared/ProcessUtils.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <algorithm>
#include <cctype>

namespace RAMFlux::Profiles {

namespace {
constexpr const char* kProfilesKey = "learnedProfiles";
constexpr size_t kMaxStoredProfiles = 256;
constexpr size_t kMaxExeLength = 64;

std::string toLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}
} // namespace

std::string AutoProfileLearner::normalizeExeName(const std::string& exeName) {
    std::string name = exeName;
    // Accept full paths by extracting the executable basename.
    const auto slash = name.find_last_of("\\/");
    if(slash != std::string::npos) name = name.substr(slash + 1);
    name = toLowerAscii(name);
    if(name.size() > kMaxExeLength) name.resize(kMaxExeLength);
    return name;
}

bool AutoProfileLearner::isProtectedProcess(const std::string& exeName) {
    const std::string lower = normalizeExeName(exeName);
    if(lower.empty()) return true;
    if(lower == "ramflux.exe" || lower == "ramfluxhelper.exe") return true;
    const std::wstring wide(lower.begin(), lower.end());
    return ProcessUtils::isKnownCriticalProcess(wide);
}

const LearnedProfile* AutoProfileLearner::find(const std::string& exeName) const {
    const std::string key = normalizeExeName(exeName);
    auto it = m_profiles.find(key);
    return it == m_profiles.end() ? nullptr : &it->second;
}

std::vector<LearnedProfile> AutoProfileLearner::profiles() const {
    std::vector<LearnedProfile> out;
    out.reserve(m_profiles.size());
    for(const auto& [key, profile] : m_profiles) {
        (void)key;
        out.push_back(profile);
    }
    return out;
}

void AutoProfileLearner::finalizeRun(const ActiveRun& run) {
    if(run.samples == 0 || run.exeName.empty()) return;
    const uint64_t avg = run.sumWorkingSet / run.samples;
    recordExecution(run.exeName, avg, run.peakWorkingSet);
}

bool AutoProfileLearner::recordExecution(const std::string& exeName,
    uint64_t avgWorkingSet, uint64_t peakWorkingSet) {
    const std::string key = normalizeExeName(exeName);
    if(key.empty() || isProtectedProcess(key)) return false;
    if(m_profiles.size() >= kMaxStoredProfiles && m_profiles.find(key) == m_profiles.end()) {
        return false;
    }
    LearnedProfile& profile = m_profiles[key];
    if(profile.exeName.empty()) profile.exeName = key;
    profile.totalExecutions++;
    profile.lastAvgWorkingSet = avgWorkingSet;
    profile.peakWorkingSet = std::max(profile.peakWorkingSet, peakWorkingSet);
    // The roadmap criterion uses strict bounds: > 1 GB average AND > 2 GB peak.
    if(avgWorkingSet > MIN_AVG_WORKING_SET_BYTES &&
       peakWorkingSet > MIN_PEAK_WORKING_SET_BYTES) {
        profile.qualifyingExecutions++;
    }
    if(!profile.autoRuleCreated &&
       profile.qualifyingExecutions >= MIN_QUALIFYING_EXECUTIONS) {
        profile.autoRuleCreated = true;
        m_pendingLearned.insert(key);
    }
    return true;
}

bool AutoProfileLearner::observe(const std::vector<WorkingSetSample>& samples) {
    std::unordered_map<uint32_t, WorkingSetSample> live;
    live.reserve(samples.size());
    for(const auto& s : samples) {
        if(s.pid <= 4 || s.workingSetBytes == 0) continue;
        if(isProtectedProcess(s.exeName)) continue;
        live.emplace(s.pid, s);
    }
    bool changed = false;
    // Finalize processes that are gone or whose PID was reused for a new exe.
    for(auto it = m_active.begin(); it != m_active.end(); ) {
        const uint32_t pid = it->first;
        auto liveIt = live.find(pid);
        const bool gone = liveIt == live.end();
        const std::string liveExe = gone ? std::string() : normalizeExeName(liveIt->second.exeName);
        if(gone || liveExe != it->second.exeName) {
            finalizeRun(it->second);
            changed = true;
            it = m_active.erase(it);
        } else {
            ++it;
        }
    }
    for(const auto& [pid, sample] : live) {
        const std::string key = normalizeExeName(sample.exeName);
        if(key.empty()) continue;
        auto& run = m_active[pid];
        if(run.exeName.empty()) run.exeName = key;
        if(run.samples >= MAX_EXECUTION_SAMPLES) continue;
        run.samples++;
        run.sumWorkingSet += sample.workingSetBytes;
        run.peakWorkingSet = std::max(run.peakWorkingSet, sample.workingSetBytes);
    }
    if(changed) save();
    return changed;
}

std::vector<std::string> AutoProfileLearner::takeNewlyLearned() {
    std::vector<std::string> out(m_pendingLearned.begin(), m_pendingLearned.end());
    m_pendingLearned.clear();
    return out;
}

bool AutoProfileLearner::load() {
    m_profiles.clear();
    m_active.clear();
    m_pendingLearned.clear();
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
    const QByteArray raw = s.value(kProfilesKey).toString().toUtf8();
    if(raw.trimmed().isEmpty()) return true;
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseError);
    if(parseError.error != QJsonParseError::NoError || !doc.isArray()) return false;
    for(const QJsonValue& value : doc.array()) {
        if(!value.isObject()) continue;
        const QJsonObject o = value.toObject();
        const std::string key = normalizeExeName(o.value("exe").toString().toStdString());
        if(key.empty() || isProtectedProcess(key)) continue;
        if(m_profiles.size() >= kMaxStoredProfiles) break;
        LearnedProfile p;
        p.exeName = key;
        p.totalExecutions = static_cast<uint32_t>(std::max(0, o.value("totalExecutions").toInt()));
        p.qualifyingExecutions = static_cast<uint32_t>(std::max(0, o.value("qualifyingExecutions").toInt()));
        p.lastAvgWorkingSet = static_cast<uint64_t>(std::max(0.0, o.value("lastAvgWorkingSet").toDouble()));
        p.peakWorkingSet = static_cast<uint64_t>(std::max(0.0, o.value("peakWorkingSet").toDouble()));
        p.autoRuleCreated = o.value("autoRuleCreated").toBool(false);
        // Clamp bogus counters from hand-edited settings.
        p.totalExecutions = std::min<uint32_t>(p.totalExecutions, 1000000);
        p.qualifyingExecutions = std::min<uint32_t>(p.qualifyingExecutions, p.totalExecutions);
        m_profiles[key] = p;
    }
    return true;
}

bool AutoProfileLearner::save() const {
    QJsonArray arr;
    size_t count = 0;
    for(const auto& [key, p] : m_profiles) {
        (void)key;
        if(count++ >= kMaxStoredProfiles) break;
        QJsonObject o;
        o["exe"] = QString::fromStdString(p.exeName);
        o["totalExecutions"] = static_cast<int>(p.totalExecutions);
        o["qualifyingExecutions"] = static_cast<int>(p.qualifyingExecutions);
        o["lastAvgWorkingSet"] = static_cast<double>(p.lastAvgWorkingSet);
        o["peakWorkingSet"] = static_cast<double>(p.peakWorkingSet);
        o["autoRuleCreated"] = p.autoRuleCreated;
        arr.append(o);
    }
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
    if(arr.isEmpty()) {
        s.remove(kProfilesKey);
    } else {
        s.setValue(kProfilesKey,
            QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact)));
    }
    s.sync();
    return s.status() == QSettings::NoError;
}

void AutoProfileLearner::clear() {
    m_profiles.clear();
    m_active.clear();
    m_pendingLearned.clear();
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
    s.remove(kProfilesKey);
    s.sync();
}

} // namespace RAMFlux::Profiles
