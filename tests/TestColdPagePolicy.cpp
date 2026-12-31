// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "TestColdPagePolicy.h"
#include "cleaner/ColdPagePolicy.h"
#include <QTest>

using namespace RAMFlux::Cleaner;

namespace {
ColdPageInput coldInput() {
    ColdPageInput in;
    in.workingSet = 200ULL * 1024 * 1024;
    in.coldPageBytes = 80ULL * 1024 * 1024; // 40% cold
    in.totalSnapshotPages = 100;
    in.idleSeconds = 120.0;
    in.hasKnownAge = true;
    return in;
}
}

void TestColdPagePolicy::testEligibleColdProcess() {
    const auto d = evaluateColdPage(coldInput(), 60);
    QVERIFY(d.eligible);
    QCOMPARE(d.reason, "eligible");
    QVERIFY(d.coldRatio > 0.39 && d.coldRatio < 0.41);
}

void TestColdPagePolicy::testThresholdsAndBoundaries() {
    // Exactly at the minimum working set and ratio thresholds is eligible.
    ColdPageInput boundary;
    boundary.workingSet = COLD_PAGE_MIN_WORKING_SET_BYTES;
    boundary.coldPageBytes = static_cast<uint64_t>(boundary.workingSet * COLD_PAGE_MIN_RATIO);
    boundary.totalSnapshotPages = 1;
    boundary.idleSeconds = 60.0;
    QVERIFY(evaluateColdPage(boundary, 60).eligible);

    auto tooSmall = coldInput();
    tooSmall.workingSet = COLD_PAGE_MIN_WORKING_SET_BYTES - 1;
    QCOMPARE(QString::fromUtf8(evaluateColdPage(tooSmall, 60).reason), QString("working_set_below_min"));
    auto tooWarm = coldInput();
    tooWarm.idleSeconds = 59.9;
    QCOMPARE(QString::fromUtf8(evaluateColdPage(tooWarm, 60).reason), QString("not_idle"));
    auto lowRatio = coldInput();
    lowRatio.coldPageBytes = static_cast<uint64_t>(lowRatio.workingSet * 0.29);
    QCOMPARE(QString::fromUtf8(evaluateColdPage(lowRatio, 60).reason), QString("cold_ratio_below_min"));
    auto noData = coldInput();
    noData.totalSnapshotPages = 0;
    QCOMPARE(QString::fromUtf8(evaluateColdPage(noData, 60).reason), QString("no_cold_data"));
    auto zeroCold = coldInput();
    zeroCold.coldPageBytes = 0;
    QCOMPARE(QString::fromUtf8(evaluateColdPage(zeroCold, 60).reason), QString("no_cold_data"));
}

void TestColdPagePolicy::testSafetyExclusions() {
    auto self = coldInput();
    self.isSelf = true;
    QVERIFY(!evaluateColdPage(self, 60).eligible);
    QCOMPARE(QString::fromUtf8(evaluateColdPage(self, 60).reason), QString("self"));

    auto critical = coldInput();
    critical.isCritical = true;
    QVERIFY(!evaluateColdPage(critical, 60).eligible);
    QCOMPARE(QString::fromUtf8(evaluateColdPage(critical, 60).reason), QString("critical"));

    auto unknownAge = coldInput();
    unknownAge.hasKnownAge = false;
    QVERIFY(!evaluateColdPage(unknownAge, 60).eligible);
    QCOMPARE(QString::fromUtf8(evaluateColdPage(unknownAge, 60).reason), QString("unknown_age"));
}

void TestColdPagePolicy::testRatioClamping() {
    QCOMPARE(coldPageRatio(10, 0), 0.0);
    QCOMPARE(coldPageRatio(300, 100), 1.0);
    QCOMPARE(coldPageRatio(50, 100), 0.5);
}
