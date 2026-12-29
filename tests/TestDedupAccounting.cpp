// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "TestDedupAccounting.h"
#include "dedup/DedupAccounting.h"
#include <QTest>

using namespace RAMFlux::Dedup;

void TestDedupAccounting::testDetectionOnlyFlag() {
    // The scanner must never claim real COW dedup until it is implemented.
    QCOMPARE(REAL_COW_DEDUP_IMPLEMENTED, false);
    QCOMPARE(DEDUP_PAGE_SIZE, 4096ULL);
}

void TestDedupAccounting::testGroupPotentialSavings() {
    QCOMPARE(groupPotentialSavingsBytes(0), 0ULL);
    QCOMPARE(groupPotentialSavingsBytes(1), 0ULL);
    // Two identical pages -> sharing them saves exactly one page.
    QCOMPARE(groupPotentialSavingsBytes(2), 4096ULL);
    QCOMPARE(groupPotentialSavingsBytes(3), 2ULL * 4096ULL);
    QCOMPARE(groupPotentialSavingsBytes(10), 9ULL * 4096ULL);
}
