// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "ConfigIO.h"
#include "core/FluxCore.h"
#include "core/ModuleManager.h"
#include "core/Logger.h"
#include "profiles/ProfileManager.h"
#include "rules/ProcessRulesEngine.h"
#include "rules/RuleTypes.h"
#include "ai/HeuristicEngine.h"
#include "shared/Constants.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QSettings>
#include <algorithm>
#include <fstream>

namespace RAMFlux::IO {

static constexpr int MAX_QOS_RULES = 100;

static bool isInternalSettingKey(const QString& key) {
    const QString k = key.toLower();
    return k.startsWith("processrules") || k.startsWith("qosrules") || k.startsWith("qosenabled");
}

static QJsonObject qosEntryToJson(const ExportData::QoSEntry& qe) {
    QJsonObject obj;
    obj["processPattern"] = QString::fromStdString(qe.processPattern);
    obj["minWorkingSetBytes"] = static_cast<qint64>(qe.minWorkingSetBytes);
    obj["maxWorkingSetBytes"] = static_cast<qint64>(qe.maxWorkingSetBytes);
    obj["maxCommitBytes"] = static_cast<qint64>(qe.maxCommitBytes);
    obj["pagePriority"] = qe.pagePriority;
    obj["ioPriority"] = qe.ioPriority;
    obj["efficiencyMode"] = qe.efficiencyMode;
    obj["killOnViolation"] = qe.killOnViolation;
    obj["active"] = qe.active;
    return obj;
}

static bool jsonToQosEntry(const QJsonObject& obj, ExportData::QoSEntry& qe) {
    const QString pattern = obj["processPattern"].toString().trimmed();
    if(pattern.isEmpty() || pattern == "*" || pattern.size() < 2 || pattern.size() > 64) return false;
    qe = ExportData::QoSEntry{};
    qe.processPattern = pattern.toStdString();
    auto bytes = [&](const char* key) -> uint64_t {
        double v = obj[key].toDouble(0.0);
        if(!(v > 0.0)) return 0;
        if(v > 1.0e15) v = 1.0e15;
        return static_cast<uint64_t>(v);
    };
    qe.minWorkingSetBytes = bytes("minWorkingSetBytes");
    qe.maxWorkingSetBytes = bytes("maxWorkingSetBytes");
    qe.maxCommitBytes = bytes("maxCommitBytes");
    qe.pagePriority = std::clamp(obj["pagePriority"].toInt(-1), -1, 7);
    qe.ioPriority = std::clamp(obj["ioPriority"].toInt(-1), -1, 3);
    qe.efficiencyMode = obj["efficiencyMode"].toBool(false);
    qe.killOnViolation = obj["killOnViolation"].toBool(false);
    qe.active = obj["active"].toBool(true);
    return true;
}

static QJsonObject ruleEntryToJson(const ExportData::RuleEntry& re) {
    QJsonObject obj;
    obj["processPattern"] = QString::fromStdString(re.processPattern);
    obj["type"] = re.type;
    obj["value"] = static_cast<qint64>(re.value);
    obj["enabled"] = re.enabled;
    obj["triggerThreshold"] = static_cast<int>(re.triggerThreshold);
    obj["triggerDurationMs"] = static_cast<int>(re.triggerDurationMs);
    obj["watchdogAction"] = re.watchdogAction;
    obj["watchdogActionArg"] = QString::fromStdString(re.watchdogActionArg);
    return obj;
}

static ExportData::RuleEntry jsonToRuleEntry(const QJsonObject& obj) {
    ExportData::RuleEntry re;
    re.processPattern = obj["processPattern"].toString().toStdString();
    int rawType = obj["type"].toInt();
    constexpr int TYPE_MIN = static_cast<int>(Rules::RuleType::CpuPriority);
    constexpr int TYPE_MAX = static_cast<int>(Rules::RuleType::WatchdogMemory);
    re.type = (rawType >= TYPE_MIN && rawType <= TYPE_MAX) ? rawType : TYPE_MIN;
    re.value = static_cast<uint64_t>(std::max(0.0, obj["value"].toDouble()));
    re.enabled = obj["enabled"].toBool();
    re.triggerThreshold = static_cast<uint32_t>(obj["triggerThreshold"].toInt());
    re.triggerDurationMs = static_cast<uint32_t>(obj["triggerDurationMs"].toInt());
    int rawAction = obj["watchdogAction"].toInt();
    constexpr int ACTION_MIN = static_cast<int>(Rules::RuleAction::None);
    constexpr int ACTION_MAX = static_cast<int>(Rules::RuleAction::Resume);
    // Block Execute (9) from imports — RCE vector, not implemented in engine
    if(rawAction == static_cast<int>(Rules::RuleAction::Execute)) rawAction = static_cast<int>(Rules::RuleAction::Log);
    re.watchdogAction = (rawAction >= ACTION_MIN && rawAction <= ACTION_MAX) ? rawAction : ACTION_MIN;
    auto arg = obj["watchdogActionArg"].toString().toStdString();
    if(arg.size() > 256) arg = arg.substr(0, 256);
    // Strip shell metachars
    arg.erase(std::remove_if(arg.begin(), arg.end(), [](char c){ return c=='&'||c=='|'||c==';'||c=='$'||c=='`'; }), arg.end());
    re.watchdogActionArg = arg;
    return re;
}

bool exportToFile(const ExportData& data, const QString& filePath) {
    QJsonObject root;
    root["exportVersion"] = Constants::APP_VERSION;
    root["appName"] = "RAMFlux";
    QJsonObject settingsObj;
    for(auto& kv : data.settings) {
        settingsObj[kv.first] = QJsonValue::fromVariant(kv.second);
    }
    root["settings"] = settingsObj;
    root["activeProfileIndex"] = data.activeProfileIndex;
    QJsonObject profileObj;
    profileObj["hasCustom"] = data.hasCustomProfile;
    profileObj["cooldownMs"] = data.customCooldownMs;
    profileObj["autoClean"] = data.customAutoClean;
    profileObj["aggressiveTrim"] = data.customAggressiveTrim;
    profileObj["gameMode"] = data.customGameMode;
    profileObj["leakDetection"] = data.customLeakDetection;
    profileObj["pollingIntervalMs"] = data.customPollingIntervalMs;
    profileObj["pressureThreshold"] = data.customPressureThreshold;
    profileObj["standbyThresholdMB"] = static_cast<qint64>(data.customStandbyThresholdMB);
    profileObj["freeMemThresholdMB"] = static_cast<qint64>(data.customFreeMemThresholdMB);
    profileObj["name"] = QString::fromStdString(data.customProfileName);
    root["customProfile"] = profileObj;
    QJsonArray rulesArr;
    for(auto& r : data.rules) {
        rulesArr.append(ruleEntryToJson(r));
    }
    root["rules"] = rulesArr;
    root["qosEnabled"] = data.qosEnabled;
    QJsonArray qosArr;
    for(auto& q : data.qosRules) {
        qosArr.append(qosEntryToJson(q));
    }
    root["qosRules"] = qosArr;
    QFile file(filePath);
    if(!file.open(QIODevice::WriteOnly)) return false;
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    file.close();
    return true;
}

ExportData collectExportData() {
    ExportData data;
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
    for(auto& key : s.allKeys()) {
        if(isInternalSettingKey(key)) continue;
        if(key.size() > 128) continue;
        data.settings.emplace_back(key, s.value(key));
    }
    auto& mm = Core::FluxCore::instance().moduleManager();
    auto* pm = dynamic_cast<Profiles::ProfileManager*>(mm.getModule("ProfileManager"));
    if(pm) {
        data.activeProfileIndex = static_cast<int>(pm->activeProfile());
        if(data.activeProfileIndex == 5) {
            auto cc = pm->customConfig();
            data.hasCustomProfile = true;
            data.customCooldownMs = cc.cooldownMs;
            data.customAutoClean = cc.autoCleanEnabled;
            data.customAggressiveTrim = cc.aggressiveTrim;
            data.customGameMode = cc.gameMode;
            data.customLeakDetection = cc.leakDetection;
            data.customPollingIntervalMs = cc.pollingIntervalMs;
            data.customPressureThreshold = cc.pressureThreshold;
            data.customStandbyThresholdMB = cc.standbyThresholdMB;
            data.customFreeMemThresholdMB = cc.freeMemThresholdMB;
            data.customProfileName = cc.name;
        }
    }
    auto* rules = dynamic_cast<Rules::ProcessRulesEngine*>(mm.getModule("ProcessRulesEngine"));
    if(rules) {
        for(auto& r : rules->allRules()) {
            ExportData::RuleEntry re;
            re.processPattern = r.processPattern;
            re.type = static_cast<int>(r.type);
            re.value = r.value;
            re.enabled = r.enabled;
            re.triggerThreshold = r.triggerThreshold;
            re.triggerDurationMs = r.triggerDurationMs;
            re.watchdogAction = static_cast<int>(r.watchdogAction);
            re.watchdogActionArg = r.watchdogActionArg;
            data.rules.push_back(re);
        }
    }
    auto* heuristic = dynamic_cast<AI::HeuristicEngine*>(mm.getModule("HeuristicEngine"));
    if(heuristic) {
        auto& qos = heuristic->qos();
        data.qosEnabled = qos.isEnabled();
        for(const auto& r : qos.rules()) {
            ExportData::QoSEntry qe;
            qe.processPattern = QString::fromStdWString(r.processPattern).toStdString();
            qe.minWorkingSetBytes = r.minWorkingSetBytes;
            qe.maxWorkingSetBytes = r.maxWorkingSetBytes;
            qe.maxCommitBytes = r.maxCommitBytes;
            qe.pagePriority = r.pagePriority;
            qe.ioPriority = r.ioPriority;
            qe.efficiencyMode = r.efficiencyMode;
            qe.killOnViolation = r.killOnViolation;
            qe.active = r.active;
            data.qosRules.push_back(qe);
        }
    }
    return data;
}

bool importFromFile(const QString& filePath, ExportData& outData) {
    QFile file(filePath);
    if(!file.open(QIODevice::ReadOnly)) return false;
    constexpr qint64 MAX_IMPORT_BYTES = 10LL * 1024 * 1024;
    if(file.size() <= 0 || file.size() > MAX_IMPORT_BYTES) {
        Core::Logger::instance().warn("[ConfigIO] Import rejected: file empty or too large");
        return false;
    }
    auto doc = QJsonDocument::fromJson(file.readAll());
    file.close();
    if(doc.isNull() || !doc.isObject()) return false;
    outData = ExportData{};
    auto root = doc.object();
    auto settingsObj = root["settings"].toObject();
    int settingCount = 0;
    for(auto it = settingsObj.begin(); it != settingsObj.end(); ++it) {
        if(settingCount++ >= 200) break;
        if(it.key().size() > 128) continue;
        outData.settings.emplace_back(it.key(), it.value().toVariant());
    }
    outData.activeProfileIndex = root["activeProfileIndex"].toInt(1);
    constexpr int PROFILE_MIN = static_cast<int>(Constants::ProfileType::Economy);
    constexpr int PROFILE_MAX = static_cast<int>(Constants::ProfileType::Custom);
    if(outData.activeProfileIndex < PROFILE_MIN || outData.activeProfileIndex > PROFILE_MAX)
        outData.activeProfileIndex = PROFILE_MIN + 1; // Balanced
    auto profileObj = root["customProfile"].toObject();
    outData.hasCustomProfile = profileObj["hasCustom"].toBool();
    outData.customCooldownMs = profileObj["cooldownMs"].toInt(30000);
    outData.customAutoClean = profileObj["autoClean"].toBool(true);
    outData.customAggressiveTrim = profileObj["aggressiveTrim"].toBool(false);
    outData.customGameMode = profileObj["gameMode"].toBool(true);
    outData.customLeakDetection = profileObj["leakDetection"].toBool(true);
    outData.customPollingIntervalMs = profileObj["pollingIntervalMs"].toInt(1000);
    outData.customPressureThreshold = profileObj["pressureThreshold"].toInt(50);
    outData.customStandbyThresholdMB = static_cast<uint64_t>(std::max(0.0, profileObj["standbyThresholdMB"].toDouble(1024)));
    outData.customFreeMemThresholdMB = static_cast<uint64_t>(std::max(0.0, profileObj["freeMemThresholdMB"].toDouble(2048)));
    outData.customProfileName = profileObj["name"].toString("Custom").toStdString();
    auto rulesArr = root["rules"].toArray();
    int ruleCount = 0;
    for(auto rv : rulesArr) {
        if(ruleCount++ >= 100) break;
        auto re = jsonToRuleEntry(rv.toObject());
        if(re.processPattern.empty() || re.processPattern.size() > 64) continue;
        if(re.processPattern == "*") continue;
        outData.rules.push_back(re);
    }
    outData.qosEnabled = root["qosEnabled"].toBool(true);
    auto qosArr = root["qosRules"].toArray();
    int qosCount = 0;
    for(auto qv : qosArr) {
        if(qosCount >= MAX_QOS_RULES) break;
        ExportData::QoSEntry qe;
        if(!jsonToQosEntry(qv.toObject(), qe)) continue;
        outData.qosRules.push_back(qe);
        qosCount++;
    }
    return true;
}

bool applyImportData(const ExportData& data) {
    auto& mm = Core::FluxCore::instance().moduleManager();
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
    size_t count = 0;
    for(auto& kv : data.settings) {
        if(count++ > 200) break;
        const QString& k = kv.first;
        if(k.size() > 128) continue;
        // QSettings keys are case-insensitive on Windows, so the filters below
        // must be too (otherwise "ProcessRules/..." bypasses them).
        const QString kLower = k.toLower();
        if(kLower.contains("..")) continue;
        if(kLower.startsWith("processrules")) continue;
        if(kLower.startsWith("rules")) continue;
        if(kLower.startsWith("qos")) continue;
        s.setValue(k, kv.second);
    }
    s.sync();
    auto* pm = dynamic_cast<Profiles::ProfileManager*>(mm.getModule("ProfileManager"));
    if(pm) {
        int pidx = data.activeProfileIndex;
        constexpr int PROFILE_MIN = static_cast<int>(Constants::ProfileType::Economy);
        constexpr int PROFILE_MAX = static_cast<int>(Constants::ProfileType::Custom);
        if(pidx < PROFILE_MIN || pidx > PROFILE_MAX) pidx = static_cast<int>(Constants::ProfileType::Balanced);
        pm->setProfile(static_cast<Constants::ProfileType>(pidx));
        if(data.hasCustomProfile) {
            Profiles::ProfileConfig cc;
            cc.cooldownMs = data.customCooldownMs;
            cc.autoCleanEnabled = data.customAutoClean;
            cc.aggressiveTrim = data.customAggressiveTrim;
            cc.gameMode = data.customGameMode;
            cc.leakDetection = data.customLeakDetection;
            cc.pollingIntervalMs = data.customPollingIntervalMs;
            cc.pressureThreshold = data.customPressureThreshold;
            cc.standbyThresholdMB = data.customStandbyThresholdMB;
            cc.freeMemThresholdMB = data.customFreeMemThresholdMB;
            cc.name = data.customProfileName;
            pm->setCustomConfig(cc);
        }
    }
    auto* engine = dynamic_cast<Rules::ProcessRulesEngine*>(mm.getModule("ProcessRulesEngine"));
    if(engine) {
        for(auto& oldRule : engine->allRules()) {
            engine->removeRule(oldRule.id);
        }
        int importedRules = 0;
        for(auto& re : data.rules) {
            if(importedRules++ >= 100) break;
            if(re.processPattern.empty() || re.processPattern.size() > 64 || re.processPattern == "*") continue;
            Rules::ProcessRule pr;
            pr.processPattern = re.processPattern;
            {   constexpr int TYPE_MIN = static_cast<int>(Rules::RuleType::CpuPriority);
                constexpr int TYPE_MAX = static_cast<int>(Rules::RuleType::WatchdogMemory);
                int t = re.type;
                pr.type = static_cast<Rules::RuleType>(t >= TYPE_MIN && t <= TYPE_MAX ? t : TYPE_MIN);
            }
            pr.value = re.value;
            pr.enabled = re.enabled;
            pr.triggerThreshold = re.triggerThreshold;
            pr.triggerDurationMs = re.triggerDurationMs;
            {   constexpr int ACTION_MIN = static_cast<int>(Rules::RuleAction::None);
                constexpr int ACTION_MAX = static_cast<int>(Rules::RuleAction::Resume);
                int a = re.watchdogAction;
                if(a == static_cast<int>(Rules::RuleAction::Execute)) a = static_cast<int>(Rules::RuleAction::Log);
                pr.watchdogAction = static_cast<Rules::RuleAction>(a >= ACTION_MIN && a <= ACTION_MAX ? a : ACTION_MIN);
            }
            {
                auto arg = re.watchdogActionArg;
                if(arg.size() > 256) arg = arg.substr(0,256);
                arg.erase(std::remove_if(arg.begin(), arg.end(), [](char c){ return c=='&'||c=='|'||c==';'||c=='$'||c=='`'; }), arg.end());
                pr.watchdogActionArg = arg;
            }
            engine->addRule(pr);
        }
    }
    auto* heuristic = dynamic_cast<AI::HeuristicEngine*>(mm.getModule("HeuristicEngine"));
    if(heuristic) {
        auto& qos = heuristic->qos();
        qos.clearRules();
        for(auto& qe : data.qosRules) {
            QoS::QoSRule rule;
            rule.processPattern = QString::fromStdString(qe.processPattern).toStdWString();
            rule.minWorkingSetBytes = qe.minWorkingSetBytes;
            rule.maxWorkingSetBytes = qe.maxWorkingSetBytes;
            rule.maxCommitBytes = qe.maxCommitBytes;
            rule.pagePriority = std::clamp(qe.pagePriority, -1, 7);
            rule.ioPriority = std::clamp(qe.ioPriority, -1, 3);
            rule.efficiencyMode = qe.efficiencyMode;
            rule.killOnViolation = qe.killOnViolation;
            rule.active = qe.active;
            qos.addRule(rule);
        }
        qos.setEnabled(data.qosEnabled);
    }
    Core::Logger::instance().info("Settings imported and applied (restart recommended)");
    return true;
}

} // namespace RAMFlux::IO
