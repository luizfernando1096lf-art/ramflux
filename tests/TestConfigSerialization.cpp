// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "TestConfigSerialization.h"
#include "io/ConfigSerialization.h"
#include "shared/Constants.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

using namespace RAMFlux::IO;

void TestConfigSerialization::testKeyFilters() {
    QVERIFY(isInternalSettingKey("ProcessRules/x"));
    QVERIFY(isInternalSettingKey("qosRules"));
    QVERIFY(isInternalSettingKey("QoSEnabled"));
    QVERIFY(isInternalSettingKey("transactionJournal"));
    QVERIFY(!isInternalSettingKey("autoOptimize"));

    QVERIFY(isImportBlockedSettingKey("..\\evil"));
    QVERIFY(isImportBlockedSettingKey("transactionJournal"));
    QVERIFY(isImportBlockedSettingKey("TransactionJournal/state"));
    QVERIFY(isImportBlockedSettingKey("Settings/.."));
    QVERIFY(isImportBlockedSettingKey("ProcessRules/x"));
    QVERIFY(isImportBlockedSettingKey("processrules"));
    QVERIFY(isImportBlockedSettingKey("Rules/x"));
    QVERIFY(isImportBlockedSettingKey("QoS/limits"));
    QVERIFY(!isImportBlockedSettingKey("autoOptimize"));
}

void TestConfigSerialization::testRoundTrip() {
    ExportData data;
    data.settings.emplace_back("autoOptimize", QVariant(true));
    data.settings.emplace_back("pollingInterval", QVariant(1500));
    data.activeProfileIndex = 3;
    data.hasCustomProfile = true;
    data.customCooldownMs = 12345;
    data.customAutoClean = false;
    data.customAggressiveTrim = true;
    data.customGameMode = false;
    data.customLeakDetection = false;
    data.customPollingIntervalMs = 750;
    data.customPressureThreshold = 70;
    data.customStandbyThresholdMB = 4096;
    data.customFreeMemThresholdMB = 8192;
    data.customProfileName = "Mine";

    ExportData::RuleEntry re;
    re.processPattern = "game.exe";
    re.type = 3;
    re.value = 42;
    re.enabled = false;
    re.triggerThreshold = 80;
    re.triggerDurationMs = 1000;
    re.watchdogAction = 8;
    re.watchdogActionArg = "safeArg";
    data.rules.push_back(re);

    ExportData::QoSEntry qe;
    qe.processPattern = "worker.exe";
    qe.minWorkingSetBytes = 1024;
    qe.maxWorkingSetBytes = 2048;
    qe.maxCommitBytes = 4096;
    qe.pagePriority = 3;
    qe.ioPriority = 1;
    qe.efficiencyMode = true;
    qe.killOnViolation = true;
    qe.active = false;
    data.qosRules.push_back(qe);
    data.qosEnabled = false;

    const QJsonObject json = exportDataToJson(data);
    QCOMPARE(json["exportVersion"].toString(), QString(RAMFlux::Constants::APP_VERSION));
    QCOMPARE(json["appName"].toString(), QString("RAMFlux"));

    const auto doc = QJsonDocument(json);
    ExportData parsed;
    QVERIFY(importDataFromJson(doc, parsed));
    QCOMPARE(parsed.settings.size(), size_t(2));
    QCOMPARE(parsed.activeProfileIndex, 3);
    QVERIFY(parsed.hasCustomProfile);
    QCOMPARE(parsed.customCooldownMs, 12345);
    QCOMPARE(parsed.customAutoClean, false);
    QCOMPARE(parsed.customAggressiveTrim, true);
    QCOMPARE(parsed.customGameMode, false);
    QCOMPARE(parsed.customLeakDetection, false);
    QCOMPARE(parsed.customPollingIntervalMs, 750);
    QCOMPARE(parsed.customPressureThreshold, 70);
    QCOMPARE(parsed.customStandbyThresholdMB, 4096ULL);
    QCOMPARE(parsed.customFreeMemThresholdMB, 8192ULL);
    QCOMPARE(parsed.customProfileName, std::string("Mine"));
    QCOMPARE(parsed.rules.size(), size_t(1));
    QCOMPARE(parsed.rules[0].processPattern, std::string("game.exe"));
    QCOMPARE(parsed.rules[0].watchdogAction, 8);
    QCOMPARE(parsed.rules[0].watchdogActionArg, std::string("safeArg"));
    QCOMPARE(parsed.qosRules.size(), size_t(1));
    QCOMPARE(parsed.qosRules[0].processPattern, std::string("worker.exe"));
    QCOMPARE(parsed.qosRules[0].pagePriority, 3);
    QCOMPARE(parsed.qosRules[0].ioPriority, 1);
    QCOMPARE(parsed.qosRules[0].efficiencyMode, true);
    QCOMPARE(parsed.qosRules[0].killOnViolation, true);
    QCOMPARE(parsed.qosRules[0].active, false);
    QCOMPARE(parsed.qosEnabled, false);
}

void TestConfigSerialization::testRejectInvalidDocuments() {
    ExportData out;
    QVERIFY(!importDataFromJson(QJsonDocument(), out));
    QVERIFY(!importDataFromJson(QJsonDocument(QJsonArray{1, 2, 3}), out));
}

void TestConfigSerialization::testSettingsCapsAndFilters() {
    QJsonObject settings;
    for(int i = 0; i < 205; ++i) {
        settings[QString("k%1").arg(i)] = i;
    }
    settings[QString(200, 'x')] = 1; // key > 128 must be skipped
    QJsonObject root;
    root["settings"] = settings;
    ExportData out;
    QVERIFY(importDataFromJson(QJsonDocument(root), out));
    QCOMPARE(out.settings.size(), size_t(200));
    for(const auto& kv : out.settings) {
        QVERIFY(kv.first.size() <= 128);
    }
}

void TestConfigSerialization::testRuleSanitization() {
    auto makeRule = [](const QString& pattern) {
        QJsonObject r;
        r["processPattern"] = pattern;
        return r;
    };
    QJsonObject a = makeRule("app.exe");
    a["type"] = 99;              // out of range -> fallback CpuPriority (0)
    a["value"] = -5;             // clamps to 0
    a["watchdogAction"] = 9;     // Execute -> Log (8)
    a["watchdogActionArg"] = QString(300, 'a') + "&|;$`b";
    QJsonObject b = makeRule("*");      // rejected
    QJsonObject c = makeRule("");       // rejected
    QJsonObject d = makeRule(QString(65, 'x')); // rejected (>64)
    QJsonObject e = makeRule("ok.exe");
    e["watchdogAction"] = 777;   // out of range -> None (0)
    e["type"] = 6;               // valid max rule type preserved

    QJsonObject root;
    root["rules"] = QJsonArray{a, b, c, d, e};
    ExportData out;
    QVERIFY(importDataFromJson(QJsonDocument(root), out));
    QCOMPARE(out.rules.size(), size_t(2));
    QCOMPARE(out.rules[0].processPattern, std::string("app.exe"));
    QCOMPARE(out.rules[0].type, 0);
    QCOMPARE(out.rules[0].value, 0ULL);
    QCOMPARE(out.rules[0].watchdogAction, 8);
    QCOMPARE(out.rules[0].watchdogActionArg.size(), size_t(256));
    QCOMPARE(out.rules[0].watchdogActionArg.find_first_of("&|;$`"), std::string::npos);
    QCOMPARE(out.rules[1].processPattern, std::string("ok.exe"));
    QCOMPARE(out.rules[1].type, 6);
    QCOMPARE(out.rules[1].watchdogAction, 0);
}

void TestConfigSerialization::testQosValidationAndCaps() {
    QJsonObject valid;
    valid["processPattern"] = "app.exe";
    valid["minWorkingSetBytes"] = 1e30; // capped at 1e15
    valid["maxWorkingSetBytes"] = -10;  // -> 0
    valid["pagePriority"] = 99;         // clamp 7
    valid["ioPriority"] = -99;          // clamp -1
    valid["active"] = false;

    QJsonObject bad1; bad1["processPattern"] = "*";
    QJsonObject bad2; bad2["processPattern"] = "";
    QJsonObject bad3; bad3["processPattern"] = "a";
    QJsonObject bad4; bad4["processPattern"] = QString(65, 'z');

    QJsonArray arr{valid, bad1, bad2, bad3, bad4};
    for(int i = 0; i < 120; ++i) {
        QJsonObject extra;
        extra["processPattern"] = QString("p%1.exe").arg(i);
        arr.append(extra);
    }
    QJsonObject root;
    root["qosRules"] = arr;
    ExportData out;
    QVERIFY(importDataFromJson(QJsonDocument(root), out));
    QCOMPARE(out.qosRules.size(), size_t(100));
    const auto& first = out.qosRules[0];
    QCOMPARE(first.processPattern, std::string("app.exe"));
    QCOMPARE(first.minWorkingSetBytes, 1000000000000000ULL);
    QCOMPARE(first.maxWorkingSetBytes, 0ULL);
    QCOMPARE(first.pagePriority, 7);
    QCOMPARE(first.ioPriority, -1);
    QCOMPARE(first.active, false);
}

void TestConfigSerialization::testProfileIndexClamp() {
    QJsonObject root;
    root["activeProfileIndex"] = 99;
    ExportData out;
    QVERIFY(importDataFromJson(QJsonDocument(root), out));
    QCOMPARE(out.activeProfileIndex, 1); // Balanced
    root["activeProfileIndex"] = -3;
    QVERIFY(importDataFromJson(QJsonDocument(root), out));
    QCOMPARE(out.activeProfileIndex, 1);
    root["activeProfileIndex"] = 5;
    QVERIFY(importDataFromJson(QJsonDocument(root), out));
    QCOMPARE(out.activeProfileIndex, 5);
}
