// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "ConfigIO.h"
#include "ConfigSerialization.h"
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
#include <QSettings>
#include <algorithm>

namespace RAMFlux::IO {

bool exportToFile(const ExportData& data, const QString& filePath) {
    QFile file(filePath);
    if(!file.open(QIODevice::WriteOnly)) return false;
    const QByteArray bytes = QJsonDocument(exportDataToJson(data)).toJson(QJsonDocument::Indented);
    const bool ok = file.write(bytes) == bytes.size();
    file.close();
    return ok;
}

ExportData collectExportData() {
    ExportData data;
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
    for(const auto& key : s.allKeys()) {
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
        for(const auto& r : rules->allRules()) {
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
    return importDataFromJson(doc, outData);
}

bool applyImportData(const ExportData& data) {
    auto& mm = Core::FluxCore::instance().moduleManager();
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
    size_t count = 0;
    for(const auto& kv : data.settings) {
        if(count++ > 200) break;
        const QString& k = kv.first;
        if(k.size() > 128) continue;
        // QSettings keys are case-insensitive on Windows, so the filters below
        // must be too (otherwise "ProcessRules/..." bypasses them).
        if(isImportBlockedSettingKey(k)) continue;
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
        for(const auto& re : data.rules) {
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
        for(const auto& qe : data.qosRules) {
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
