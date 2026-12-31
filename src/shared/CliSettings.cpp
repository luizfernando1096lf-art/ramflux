// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "shared/CliSettings.h"
#include "shared/Constants.h"
#include <algorithm>

namespace RAMFlux::Cli {

int findProfileIndex(const QString& value) {
    const QString v = value.trimmed();
    bool ok = false;
    int n = v.toInt(&ok);
    if(ok) return (n >= 0 && n <= 5) ? n : -1;
    for(int i = 0; i <= 5; ++i) {
        if(v.compare(QString::fromLatin1(Constants::ProfileNames[i]), Qt::CaseInsensitive) == 0)
            return i;
    }
    return -1;
}

bool isBoolSettingKey(const QString& key) {
    static const char* const keys[] = {
        "autooptimize", "gamemode", "miningmode", "aiheuristics", "autogamedetect",
        "startminimized", "notifyclean", "areastandby", "areamodified", "areaworkingset",
        "areafilecache", "areacombined", "areadefrag", "probalance", "startupoptimize",
        "rulesenabled", "watchdogenabled"
    };
    for(const char* k : keys) {
        if(key == QLatin1String(k)) return true;
    }
    return false;
}

bool parseBoolSetting(const QString& value, bool& out) {
    const QString v = value.trimmed().toLower();
    if(v == "true" || v == "1" || v == "yes" || v == "on") { out = true; return true; }
    if(v == "false" || v == "0" || v == "no" || v == "off") { out = false; return true; }
    return false;
}

bool parseClampedIntSetting(const QString& key, const QString& value, int& out) {
    struct IntRange { const char* key; int lo; int hi; };
    static const IntRange ranges[] = {
        {"profileindex", 0, 5}, {"profile", 0, 5}, {"themeindex", 0, 2},
        {"scheduleindex", 0, 7}, {"pollinginterval", 200, 5000},
        {"leakthreshold", 50, 2000}, {"freememthresholdgb", 1, 16},
        {"probalancememmb", 128, 4096}, {"startupdelaysec", 10, 300}
    };
    for(const auto& r : ranges) {
        if(key == QLatin1String(r.key)) {
            bool ok = false;
            const int n = value.trimmed().toInt(&ok);
            if(!ok) return false;
            out = std::clamp(n, r.lo, r.hi);
            return true;
        }
    }
    return false;
}

bool isInternalConfigKey(const QString& key) {
    const QString k = key.toLower();
    return k.startsWith("processrules") || k.startsWith("qosrules") || k.startsWith("qosenabled")
        || k.startsWith("learnedprofiles") || k.startsWith("transactionjournal");
}

QString canonicalSettingKey(const QString& keyLower) {
    struct KeyMap { const char* lower; const char* canonical; };
    static const KeyMap keys[] = {
        {"autooptimize", "autoOptimize"}, {"gamemode", "gameMode"}, {"miningmode", "miningMode"},
        {"aiheuristics", "aiHeuristics"}, {"autogamedetect", "autoGameDetect"},
        {"startminimized", "startMinimized"}, {"notifyclean", "notifyClean"},
        {"areastandby", "areaStandby"}, {"areamodified", "areaModified"},
        {"areaworkingset", "areaWorkingSet"}, {"areafilecache", "areaFileCache"},
        {"areacombined", "areaCombined"}, {"areadefrag", "areaDefrag"},
        {"probalance", "proBalance"}, {"startupoptimize", "startupOptimize"},
        {"rulesenabled", "rulesEnabled"}, {"watchdogenabled", "watchdogEnabled"},
        {"profileindex", "profileIndex"}, {"profile", "profile"},
        {"themeindex", "themeIndex"}, {"scheduleindex", "scheduleIndex"},
        {"pollinginterval", "pollingInterval"}, {"leakthreshold", "leakThreshold"},
        {"freememthresholdgb", "freeMemThresholdGB"}, {"probalancememmb", "proBalanceMemMB"},
        {"startupdelaysec", "startupDelaySec"}
    };
    for(const auto& k : keys) {
        if(keyLower == QLatin1String(k.lower)) return QString::fromLatin1(k.canonical);
    }
    return keyLower;
}

} // namespace RAMFlux::Cli
