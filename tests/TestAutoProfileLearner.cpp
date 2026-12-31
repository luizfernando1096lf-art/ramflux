// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "TestAutoProfileLearner.h"
#include "profiles/AutoProfileLearner.h"
#include <QTest>

using namespace RAMFlux::Profiles;

namespace {
constexpr uint64_t GB = 1024ULL * 1024 * 1024;
}

void TestAutoProfileLearner::testThresholdRequiresThreeExecutions() {
    AutoProfileLearner learner;
    const std::vector<WorkingSetSample> running = {
        {1234, "heavyworker.exe", 2500ULL * 1024 * 1024}
    };
    for(int i = 0; i < 2; ++i) {
        learner.observe(running);
        learner.observe({});
    }
    QVERIFY(learner.takeNewlyLearned().empty());
    const auto* p = learner.find("heavyworker.exe");
    QVERIFY(p != nullptr);
    QCOMPARE(p->totalExecutions, 2u);
    QCOMPARE(p->qualifyingExecutions, 2u);
    QVERIFY(!p->autoRuleCreated);

    learner.observe(running);
    learner.observe({});
    auto learned = learner.takeNewlyLearned();
    QCOMPARE(learned.size(), 1u);
    QCOMPARE(QString::fromStdString(learned[0]), QStringLiteral("heavyworker.exe"));
    p = learner.find("heavyworker.exe");
    QCOMPARE(p->totalExecutions, 3u);
    QCOMPARE(p->autoRuleCreated, true);
    // The learned profile is announced only once.
    QVERIFY(learner.takeNewlyLearned().empty());
}

void TestAutoProfileLearner::testStrictBounds() {
    AutoProfileLearner learner;
    // Average exactly 1 GB and peak exactly 2 GB must not qualify (strict >).
    const std::vector<WorkingSetSample> edge = {
        {2001, "edge.exe", GB},
        {2002, "peak.exe", 2ULL * GB},
    };
    for(int i = 0; i < 3; ++i) {
        learner.observe(edge);
        learner.observe({});
    }
    QVERIFY(learner.takeNewlyLearned().empty());
    const auto* edgeProfile = learner.find("edge.exe");
    QVERIFY(edgeProfile != nullptr);
    QCOMPARE(edgeProfile->qualifyingExecutions, 0u);
    const auto* peakProfile = learner.find("peak.exe");
    QVERIFY(peakProfile != nullptr);
    QCOMPARE(peakProfile->qualifyingExecutions, 0u);
}

void TestAutoProfileLearner::testCriticalProcessIgnored() {
    AutoProfileLearner learner;
    const std::vector<WorkingSetSample> samples = {
        {4, "System", 4ULL * GB},
        {500, "lsass.exe", 4ULL * GB},
        {501, "RAMFlux.exe", 4ULL * GB},
        {502, "C:\\Windows\\System32\\svchost.exe", 4ULL * GB},
    };
    for(int i = 0; i < 4; ++i) {
        learner.observe(samples);
        learner.observe({});
    }
    QVERIFY(learner.profiles().empty());
    QVERIFY(learner.takeNewlyLearned().empty());
    QVERIFY(AutoProfileLearner::isProtectedProcess("lsass.exe"));
    QVERIFY(AutoProfileLearner::isProtectedProcess("CSRSS.EXE"));
    QVERIFY(!AutoProfileLearner::isProtectedProcess("heavyworker.exe"));
}

void TestAutoProfileLearner::testPidReuseFinalizesRun() {
    AutoProfileLearner learner;
    // First process with PID 777 runs, then PID 777 is reused by another exe.
    learner.observe({{777, "first.exe", 2500ULL * 1024 * 1024}});
    learner.observe({{777, "second.exe", 100ULL * 1024 * 1024}});
    const auto* first = learner.find("first.exe");
    QVERIFY(first != nullptr);
    QCOMPARE(first->totalExecutions, 1u);
    QCOMPARE(first->qualifyingExecutions, 1u);
    // The new process is still running, so it has no finalized profile yet.
    QVERIFY(learner.find("second.exe") == nullptr);
    learner.observe({});
    const auto* second = learner.find("second.exe");
    QVERIFY(second != nullptr);
    QCOMPARE(second->totalExecutions, 1u);
    QCOMPARE(second->qualifyingExecutions, 0u);
}

void TestAutoProfileLearner::testPersistenceRoundTrip() {
    {
        AutoProfileLearner learner;
        learner.clear();
        const std::vector<WorkingSetSample> samples = {
            {4321, "persisted.exe", 2500ULL * 1024 * 1024},
        };
        for(int i = 0; i < 3; ++i) {
            learner.observe(samples);
            learner.observe({});
        }
        QCOMPARE(learner.takeNewlyLearned().size(), 1u);
    }
    AutoProfileLearner reloaded;
    QVERIFY(reloaded.load());
    const auto* p = reloaded.find("persisted.exe");
    QVERIFY(p != nullptr);
    QCOMPARE(p->totalExecutions, 3u);
    QCOMPARE(p->qualifyingExecutions, 3u);
    QCOMPARE(p->autoRuleCreated, true);
    QVERIFY(reloaded.takeNewlyLearned().empty());
    reloaded.clear();
    QVERIFY(reloaded.profiles().empty());
}
