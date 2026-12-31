// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "ConfigSerialization.h"
#include "rules/RuleTypes.h"
#include "shared/Constants.h"
#include <QJsonArray>
#include <algorithm>

namespace RAMFlux::IO {

static constexpr int MAX_QOS_RULES = 100;

bool isInternalSettingKey(const QString& key) {
    const QString k = key.toLower();
    return k.startsWith("processrules") || k.startsWith("qosrules") || k.startsWith("qosenabled")
        || k.startsWith("learnedprofiles") || k.startsWith("transactionjournal");
}

bool isImportBlockedSettingKey(const QString& key) {
    const QString k = key.toLower();
    if(k.contains("..")) return true;
    if(k.startsWith("processrules")) return true;
    if(k.startsWith("rules")) return true;
    if(k.startsWith("qos")) return true;
    if(k.startsWith("learnedprofiles")) return true;
    if(k.startsWith("transactionjournal")) return true;
    return false;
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

QJsonObject exportDataToJson(const ExportData& data) {
    QJsonObject root;
    root["exportVersion"] = Constants::APP_VERSION;
    root["appName"] = "RAMFlux";
    QJsonObject settingsObj;
    for(const auto& kv : data.settings) {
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
    for(const auto& r : data.rules) {
        rulesArr.append(ruleEntryToJson(r));
    }
    root["rules"] = rulesArr;
    root["qosEnabled"] = data.qosEnabled;
    QJsonArray qosArr;
    for(const auto& q : data.qosRules) {
        qosArr.append(qosEntryToJson(q));
    }
    root["qosRules"] = qosArr;
    return root;
}

bool importDataFromJson(const QJsonDocument& doc, ExportData& outData) {
    if(doc.isNull() || !doc.isObject()) return false;
    const QJsonObject root = doc.object();
    ExportData parsed;
    auto settingsObj = root["settings"].toObject();
    int settingCount = 0;
    for(auto it = settingsObj.begin(); it != settingsObj.end(); ++it) {
        if(settingCount++ >= 200) break;
        if(it.key().size() > 128) continue;
        parsed.settings.emplace_back(it.key(), it.value().toVariant());
    }
    parsed.activeProfileIndex = root["activeProfileIndex"].toInt(1);
    constexpr int PROFILE_MIN = static_cast<int>(Constants::ProfileType::Economy);
    constexpr int PROFILE_MAX = static_cast<int>(Constants::ProfileType::Custom);
    if(parsed.activeProfileIndex < PROFILE_MIN || parsed.activeProfileIndex > PROFILE_MAX)
        parsed.activeProfileIndex = PROFILE_MIN + 1; // Balanced
    auto profileObj = root["customProfile"].toObject();
    parsed.hasCustomProfile = profileObj["hasCustom"].toBool();
    parsed.customCooldownMs = profileObj["cooldownMs"].toInt(30000);
    parsed.customAutoClean = profileObj["autoClean"].toBool(true);
    parsed.customAggressiveTrim = profileObj["aggressiveTrim"].toBool(false);
    parsed.customGameMode = profileObj["gameMode"].toBool(true);
    parsed.customLeakDetection = profileObj["leakDetection"].toBool(true);
    parsed.customPollingIntervalMs = profileObj["pollingIntervalMs"].toInt(1000);
    parsed.customPressureThreshold = profileObj["pressureThreshold"].toInt(50);
    parsed.customStandbyThresholdMB = static_cast<uint64_t>(std::max(0.0, profileObj["standbyThresholdMB"].toDouble(1024)));
    parsed.customFreeMemThresholdMB = static_cast<uint64_t>(std::max(0.0, profileObj["freeMemThresholdMB"].toDouble(2048)));
    parsed.customProfileName = profileObj["name"].toString("Custom").toStdString();
    auto rulesArr = root["rules"].toArray();
    int ruleCount = 0;
    for(auto rv : rulesArr) {
        if(ruleCount++ >= 100) break;
        auto re = jsonToRuleEntry(rv.toObject());
        if(re.processPattern.empty() || re.processPattern.size() > 64) continue;
        if(re.processPattern == "*") continue;
        parsed.rules.push_back(re);
    }
    parsed.qosEnabled = root["qosEnabled"].toBool(true);
    auto qosArr = root["qosRules"].toArray();
    int qosCount = 0;
    for(auto qv : qosArr) {
        if(qosCount >= MAX_QOS_RULES) break;
        ExportData::QoSEntry qe;
        if(!jsonToQosEntry(qv.toObject(), qe)) continue;
        parsed.qosRules.push_back(qe);
        qosCount++;
    }
    outData = std::move(parsed);
    return true;
}

} // namespace RAMFlux::IO
