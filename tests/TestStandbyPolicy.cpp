// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "TestStandbyPolicy.h"
#include "standby/StandbyPriorityPolicy.h"
#include <QTest>

using namespace RAMFlux::Standby;

void TestStandbyPolicy::testLowPressureTargetsPriorityZero() {
    const uint32_t buckets[8] = {10, 20, 30, 40, 50, 60, 70, 80};
    const auto plan = planForPressure(25, buckets);
    QCOMPARE(plan.targetPriority, uint8_t(0));
    QVERIFY(plan.purgePriorityZero);
    QVERIFY(!plan.demoteEligibleProcesses);
    QVERIFY(!plan.fullPurge);
    QCOMPARE(plan.eligiblePages, uint64_t(10));
    QCOMPARE(plan.totalPages, uint64_t(360));
}

void TestStandbyPolicy::testHighPressureDemotesAndPurges() {
    const uint32_t buckets[8] = {1, 2, 4, 8, 16, 32, 64, 128};
    const auto mid = planForPressure(60, buckets);
    QCOMPARE(mid.targetPriority, uint8_t(2));
    QVERIFY(mid.demoteEligibleProcesses);
    QVERIFY(!mid.fullPurge);
    QCOMPARE(mid.eligiblePages, uint64_t(7));

    const auto high = planForPressure(80, buckets);
    QCOMPARE(high.targetPriority, uint8_t(5));
    QVERIFY(high.demoteEligibleProcesses);
    QVERIFY(!high.fullPurge);
    QCOMPARE(high.eligiblePages, uint64_t(63));
    QCOMPARE(high.totalPages, uint64_t(255));
}

void TestStandbyPolicy::testCriticalPressureFullPurge() {
    const uint32_t buckets[8] = {1, 1, 1, 1, 1, 1, 1, 1};
    const auto plan = planForPressure(95, buckets);
    QCOMPARE(plan.targetPriority, uint8_t(7));
    QVERIFY(plan.fullPurge);
    QCOMPARE(plan.eligiblePages, uint64_t(8));
}

void TestStandbyPolicy::testBucketsAndClamping() {
    const uint32_t buckets[8] = {5, 5, 5, 5, 5, 5, 5, 5};
    // Null bucket array (unsupported query) still produces a safe plan.
    const auto unknown = planForPressure(55, nullptr);
    QCOMPARE(unknown.targetPriority, uint8_t(2));
    QVERIFY(unknown.demoteEligibleProcesses);
    QCOMPARE(unknown.totalPages, uint64_t(0));

    // Out-of-range pressure values are clamped to 0..100.
    const auto below = planForPressure(-20, buckets);
    QCOMPARE(below.targetPriority, uint8_t(0));
    const auto above = planForPressure(500, buckets);
    QVERIFY(above.fullPurge);
    QCOMPARE(above.targetPriority, uint8_t(7));
}

void TestStandbyPolicy::testPriorityLabels() {
    QVERIFY(QString(priorityLabel(0)).contains("0"));
    QVERIFY(QString(priorityLabel(7)).contains("7"));
    QVERIFY(QString(priorityLabel(3)).contains("3"));
    QVERIFY(QString(priorityLabel(99)).contains("?"));
}
