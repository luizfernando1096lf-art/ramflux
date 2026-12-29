// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "TestQosPersistence.h"
#include "qos/MemoryQoS.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QTest>

using namespace RAMFlux::QoS;

namespace {
QSettings makeSettings() {
    return QSettings(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
}
QoSRule makeRule(const std::wstring& pattern) {
    QoSRule r;
    r.processPattern = pattern;
    r.maxWorkingSetBytes = 512ULL * 1024 * 1024;
    r.pagePriority = 2;
    return r;
}
} // namespace

void TestQosPersistence::init() {
    QSettings s = makeSettings();
    s.clear();
    s.sync();
}

void TestQosPersistence::cleanup() {
    QSettings s = makeSettings();
    s.clear();
    s.sync();
}

void TestQosPersistence::testAddRemoveAndPersist() {
    MemoryQoS qos;
    qos.addRule(makeRule(L"game.exe"));
    qos.addRule(makeRule(L"worker.exe"));
    QCOMPARE(qos.rules().size(), size_t(2));

    // Persisted immediately by addRule
    QSettings s = makeSettings();
    const QByteArray raw = s.value("qosRules").toString().toUtf8();
    const auto doc = QJsonDocument::fromJson(raw);
    QVERIFY(doc.isArray());
    QCOMPARE(doc.array().size(), 2);
    QCOMPARE(doc.array()[0].toObject()["pattern"].toString(), QString("game.exe"));

    QVERIFY(!qos.removeRule(5));
    QVERIFY(qos.removeRule(0));
    QCOMPARE(qos.rules().size(), size_t(1));
    QCOMPARE(QString::fromStdWString(qos.rules()[0].processPattern), QString("worker.exe"));

    qos.clearRules();
    QVERIFY(qos.rules().empty());
    const auto docAfter = QJsonDocument::fromJson(
        s.value("qosRules").toString().toUtf8());
    QVERIFY(docAfter.isArray());
    QCOMPARE(docAfter.array().size(), 0);
}

void TestQosPersistence::testRuleValidation() {
    MemoryQoS qos;
    qos.addRule(makeRule(L""));
    qos.addRule(makeRule(L"*"));
    qos.addRule(makeRule(L"a"));               // too short
    qos.addRule(makeRule(std::wstring(65, L'x'))); // too long
    QVERIFY(qos.rules().empty());

    qos.addRule(makeRule(L"ab"));              // minimum length 2
    qos.addRule(makeRule(std::wstring(64, L'x'))); // maximum length 64
    QCOMPARE(qos.rules().size(), size_t(2));
}

void TestQosPersistence::testRuleCap() {
    MemoryQoS qos;
    qos.setEnabled(true);
    for(int i = 0; i < MemoryQoS::MAX_RULES + 5; ++i) {
        qos.addRule(makeRule(L"p" + std::to_wstring(i) + L".exe"));
    }
    QCOMPARE(qos.rules().size(), size_t(MemoryQoS::MAX_RULES));
}

void TestQosPersistence::testEnabledPersists() {
    MemoryQoS qos;
    QVERIFY(qos.isEnabled());
    qos.setEnabled(false);
    QVERIFY(!qos.isEnabled());
    QSettings s = makeSettings();
    QCOMPARE(s.value("qosEnabled").toBool(), false);

    MemoryQoS reloaded;
    reloaded.loadRules();
    QVERIFY(!reloaded.isEnabled());
}

void TestQosPersistence::testLoadRulesFiltersAndClamps() {
    QJsonObject valid;
    valid["pattern"] = "good.exe";
    valid["minWorkingSetBytes"] = 1e30;
    valid["maxWorkingSetBytes"] = -1;
    valid["pagePriority"] = 99;
    valid["ioPriority"] = 99;
    valid["efficiencyMode"] = true;
    valid["active"] = false;

    QJsonObject star; star["pattern"] = "*";
    QJsonObject empty; empty["pattern"] = "";
    QJsonObject one; one["pattern"] = "a";
    QJsonObject longp; longp["pattern"] = QString(65, 'q');

    QJsonArray arr{valid, star, empty, one, longp};
    for(int i = 0; i < 120; ++i) {
        QJsonObject o;
        o["pattern"] = QString("p%1.exe").arg(i);
        arr.append(o);
    }

    QSettings s = makeSettings();
    s.setValue("qosRules", QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact)));
    s.setValue("qosEnabled", false);
    s.sync();

    MemoryQoS qos;
    qos.loadRules();
    QCOMPARE(qos.rules().size(), size_t(MemoryQoS::MAX_RULES));
    QVERIFY(!qos.isEnabled());
    const QoSRule r = qos.rules()[0];
    QCOMPARE(QString::fromStdWString(r.processPattern), QString("good.exe"));
    QCOMPARE(r.minWorkingSetBytes, 1000000000000000ULL);
    QCOMPARE(r.maxWorkingSetBytes, 0ULL);
    QCOMPARE(r.pagePriority, 7);
    QCOMPARE(r.ioPriority, 3);
    QCOMPARE(r.efficiencyMode, true);
    QCOMPARE(r.active, false);
    QCOMPARE(QString::fromStdWString(qos.rules()[1].processPattern), QString("p0.exe"));
}
