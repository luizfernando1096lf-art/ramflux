// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "TestQosRollback.h"
#include "TestFakePlatform.h"
#include "qos/MemoryQoS.h"
#include "telemetry/MemorySnapshot.h"
#include <QCoreApplication>
#include <QDir>
#include <QSettings>
#include <QTest>
#include <map>
#include <random>

using namespace RAMFlux::QoS;
using namespace RAMFlux::TestFake;

namespace {
QSettings makeSettings() {
    return QSettings(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
}
QProcess* startPing(QObject* parent) {
    auto* p = new QProcess(parent);
    const QString sysRoot = qEnvironmentVariable("SystemRoot", "C:\\Windows");
    p->setProgram(QDir(sysRoot).filePath("System32/ping.exe"));
    p->setArguments({"-n", "600", "127.0.0.1"});
    p->setProcessChannelMode(QProcess::MergedChannels);
    p->start();
    return p;
}
FakeProcess makeFake(uint32_t pid, const std::wstring& name) {
    FakeProcess p;
    p.pid = pid;
    p.name = name;
    p.workingSet = 128ULL * 1024 * 1024;
    p.privateUsage = 96ULL * 1024 * 1024;
    p.pagePriority = 5;
    p.ioPriority = 2;
    p.efficiency = false;
    p.alive = true;
    return p;
}
QoSRule makeRule() {
    QoSRule r;
    r.processPattern = L"ping.exe";
    r.pagePriority = 2;
    r.ioPriority = 0;
    r.efficiencyMode = true;
    r.maxWorkingSetBytes = 256ULL * 1024 * 1024;
    return r;
}
} // namespace

void TestQosRollback::initTestCase() {
    m_child1 = startPing(this);
    m_child2 = startPing(this);
    QVERIFY2(m_child1->waitForStarted(5000), qPrintable(m_child1->errorString()));
    QVERIFY2(m_child2->waitForStarted(5000), qPrintable(m_child2->errorString()));
    QVERIFY(m_child1->processId() > 0);
    QVERIFY(m_child2->processId() > 0);
}

void TestQosRollback::cleanupTestCase() {
    for(QProcess* p : {m_child1, m_child2}) {
        if(p) {
            p->kill();
            p->waitForFinished(3000);
        }
    }
}

void TestQosRollback::init() {
    QSettings s = makeSettings();
    s.clear();
    s.sync();
    reset();
}

void TestQosRollback::cleanup() {
    QSettings s = makeSettings();
    s.clear();
    s.sync();
    reset();
}

uint32_t TestQosRollback::childPid(int index) const {
    QProcess* p = index == 0 ? m_child1 : m_child2;
    return static_cast<uint32_t>(p->processId());
}

void TestQosRollback::testApplyAndRevertRestoresOriginalState() {
    const uint32_t pid = childPid(0);
    // The real child is ping.exe so ProcessUtils::verifyProcessName matches.
    FakeProcess original = makeFake(pid, L"ping.exe");
    original.pagePriority = 5;
    original.ioPriority = 2;
    original.efficiency = false;
    addProcess(original);

    MemoryQoS qos;
    qos.setEnabled(true);
    qos.addRule(makeRule());
    RAMFlux::Telemetry::MemorySnapshot snap{};
    const auto enf = qos.enforce(snap);
    QVERIFY(enf.actionsTaken >= 4);
    QVERIFY(enf.rulesApplied >= 1);

    auto applied = getProcess(pid);
    QCOMPARE(applied.pagePriority, 2);
    QCOMPARE(applied.ioPriority, 0);
    QCOMPARE(applied.efficiency, true);
    QCOMPARE(applied.firewallActive, true);
    QCOMPARE(applied.firewallLimit, uint64_t(256ULL * 1024 * 1024));

    qos.setEnabled(false);
    auto reverted = getProcess(pid);
    QCOMPARE(reverted.pagePriority, original.pagePriority);
    QCOMPARE(reverted.ioPriority, original.ioPriority);
    QCOMPARE(reverted.efficiency, original.efficiency);
    QCOMPARE(reverted.firewallActive, false);
    QCOMPARE(reverted.firewallLimit, uint64_t(0));
}

void TestQosRollback::testRemoveRuleReverts() {
    const uint32_t pid = childPid(0);
    FakeProcess original = makeFake(pid, L"ping.exe");
    addProcess(original);

    MemoryQoS qos;
    qos.addRule(makeRule());
    RAMFlux::Telemetry::MemorySnapshot snap{};
    qos.enforce(snap);
    QCOMPARE(getProcess(pid).pagePriority, 2);
    QVERIFY(qos.removeRule(0));
    auto after = getProcess(pid);
    QCOMPARE(after.pagePriority, original.pagePriority);
    QCOMPARE(after.ioPriority, original.ioPriority);
    QCOMPARE(after.efficiency, original.efficiency);
    QCOMPARE(after.firewallActive, false);
}

void TestQosRollback::testRandomizedRollbackFuzz() {
    std::mt19937 rng(0x5EED2026u);
    auto chance = [&](int percent) { return static_cast<int>(rng() % 100) < percent; };
    auto randInt = [&](int lo, int hi) {
        return lo + static_cast<int>(rng() % static_cast<unsigned>(hi - lo + 1));
    };
    const uint32_t pids[2] = {childPid(0), childPid(1)};
    RAMFlux::Telemetry::MemorySnapshot snap{};

    for(int iter = 0; iter < 50; ++iter) {
        reset();
        std::map<uint32_t, FakeProcess> originals;
        for(uint32_t pid : pids) {
            FakeProcess p = makeFake(pid, L"ping.exe");
            p.pagePriority = randInt(1, 7);
            p.ioPriority = randInt(0, 3);
            p.efficiency = chance(50);
            p.workingSet = static_cast<uint64_t>(randInt(50, 400)) * 1024 * 1024;
            p.privateUsage = p.workingSet / 2;
            addProcess(p);
            originals[pid] = p;
        }
        Failures f;
        f.setPage = chance(20);
        f.getPageInvalid = chance(10);
        f.setIo = chance(20);
        f.getIoInvalid = chance(10);
        f.setEfficiency = chance(20);
        f.setFirewall = chance(20);
        f.releaseFirewall = chance(10);
        setFailures(f);

        MemoryQoS qos;
        qos.setEnabled(true);
        const int ruleCount = randInt(1, 2);
        for(int r = 0; r < ruleCount; ++r) {
            QoSRule rule;
            rule.processPattern = (chance(50)) ? L"ping.exe" : L"ping*";
            rule.pagePriority = chance(30) ? -1 : randInt(1, 7);
            rule.ioPriority = chance(30) ? -1 : randInt(0, 3);
            rule.efficiencyMode = chance(50);
            rule.maxWorkingSetBytes = chance(50)
                ? 0 : static_cast<uint64_t>(randInt(50, 500)) * 1024 * 1024;
            rule.killOnViolation = false;
            qos.addRule(rule);
        }
        const auto enf = qos.enforce(snap);
        Q_UNUSED(enf);
        // Disabling must revert every applied field back to the exact original.
        // A transient OS failure keeps the saved state so a retry finishes the
        // rollback; once failures clear, no modified state may remain.
        qos.setEnabled(false);
        setFailures(Failures{});
        qos.setEnabled(false);
        for(uint32_t pid : pids) {
            const auto cur = getProcess(pid);
            const auto& orig = originals[pid];
            QCOMPARE(cur.pagePriority, orig.pagePriority);
            QCOMPARE(cur.ioPriority, orig.ioPriority);
            QCOMPARE(cur.efficiency, orig.efficiency);
            QCOMPARE(cur.firewallActive, orig.firewallActive);
            QVERIFY(!cur.firewallActive);
        }
    }
}

void TestQosRollback::testPidReuseDoesNotTouchNewProcess() {
    const uint32_t pid = childPid(0);
    // Fake entry claims a different image name than the real child (ping.exe),
    // simulating a stale saved state whose PID was reused by another process.
    FakeProcess stale = makeFake(pid, L"other.exe");
    addProcess(stale);

    MemoryQoS qos;
    QoSRule rule = makeRule();
    rule.processPattern = L"other.exe";
    qos.addRule(rule);
    RAMFlux::Telemetry::MemorySnapshot snap{};
    qos.enforce(snap);
    auto applied = getProcess(pid);
    QCOMPARE(applied.pagePriority, 2);
    QCOMPARE(applied.firewallActive, true);

    qos.setEnabled(false);
    auto after = getProcess(pid);
    // Firewall entry is released safely, but the reused process is not touched.
    QCOMPARE(after.firewallActive, false);
    QCOMPARE(after.pagePriority, 2);
}
