// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "TestCliSettings.h"
#include "shared/CliSettings.h"
#include <QTest>

using namespace RAMFlux::Cli;

void TestCliSettings::testFindProfileIndex() {
    QCOMPARE(findProfileIndex("0"), 0);
    QCOMPARE(findProfileIndex("5"), 5);
    QCOMPARE(findProfileIndex(" 2 "), 2);
    QCOMPARE(findProfileIndex("6"), -1);
    QCOMPARE(findProfileIndex("-1"), -1);
    QCOMPARE(findProfileIndex("Balanced"), 1);
    QCOMPARE(findProfileIndex("gAmInG"), 3);
    QCOMPARE(findProfileIndex("custom"), 5);
    QCOMPARE(findProfileIndex("nope"), -1);
    QCOMPARE(findProfileIndex(""), -1);
}

void TestCliSettings::testBoolSettingKeys() {
    QVERIFY(isBoolSettingKey("autooptimize"));
    QVERIFY(isBoolSettingKey("gamemode"));
    QVERIFY(isBoolSettingKey("watchdogenabled"));
    QVERIFY(!isBoolSettingKey("profileindex"));
    QVERIFY(!isBoolSettingKey("AutoOptimize")); // keys are normalized lowercase by callers
    QVERIFY(!isBoolSettingKey(""));
}

void TestCliSettings::testParseBoolSetting() {
    bool out = false;
    QVERIFY(parseBoolSetting("true", out) && out);
    QVERIFY(parseBoolSetting("1", out) && out);
    QVERIFY(parseBoolSetting(" YES ", out) && out);
    QVERIFY(parseBoolSetting("on", out) && out);
    QVERIFY(parseBoolSetting("false", out) && !out);
    QVERIFY(parseBoolSetting("0", out) && !out);
    QVERIFY(parseBoolSetting("No", out) && !out);
    out = true;
    QVERIFY(parseBoolSetting("off", out) && !out);
    QVERIFY(!parseBoolSetting("maybe", out));
    QVERIFY(!parseBoolSetting("", out));
}

void TestCliSettings::testParseClampedIntSetting() {
    int out = 0;
    QVERIFY(parseClampedIntSetting("profileindex", "3", out));
    QCOMPARE(out, 3);
    QVERIFY(parseClampedIntSetting("profileindex", "99", out));
    QCOMPARE(out, 5);
    QVERIFY(parseClampedIntSetting("profileindex", "-4", out));
    QCOMPARE(out, 0);
    QVERIFY(parseClampedIntSetting("pollinginterval", "10", out));
    QCOMPARE(out, 200);
    QVERIFY(parseClampedIntSetting("pollinginterval", "99999", out));
    QCOMPARE(out, 5000);
    QVERIFY(parseClampedIntSetting("themeindex", " 2 ", out));
    QCOMPARE(out, 2);
    QVERIFY(parseClampedIntSetting("startupdelaysec", "15", out));
    QCOMPARE(out, 15);
    QVERIFY(!parseClampedIntSetting("pollinginterval", "abc", out));
    QVERIFY(!parseClampedIntSetting("unknownkey", "10", out));
    QVERIFY(!parseClampedIntSetting("leakthreshold", "", out));
}

void TestCliSettings::testInternalConfigKey() {
    QVERIFY(isInternalConfigKey("processRules"));
    QVERIFY(isInternalConfigKey("ProcessRules/123"));
    QVERIFY(isInternalConfigKey("qosRules"));
    QVERIFY(isInternalConfigKey("qosEnabled"));
    QVERIFY(isInternalConfigKey("transactionJournal"));
    QVERIFY(isInternalConfigKey("transactionjournal"));
    QVERIFY(!isInternalConfigKey("autoOptimize"));
    QVERIFY(!isInternalConfigKey("qosSomethingElse"));
}

void TestCliSettings::testCanonicalSettingKey() {
    QCOMPARE(canonicalSettingKey("autooptimize"), QString("autoOptimize"));
    QCOMPARE(canonicalSettingKey("profileindex"), QString("profileIndex"));
    QCOMPARE(canonicalSettingKey("freememthresholdgb"), QString("freeMemThresholdGB"));
    QCOMPARE(canonicalSettingKey("watchdogenabled"), QString("watchdogEnabled"));
    QCOMPARE(canonicalSettingKey("unknown"), QString("unknown"));
}
