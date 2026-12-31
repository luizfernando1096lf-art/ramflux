// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QObject>
#include <QProcess>

class TestQosRollback : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void cleanupTestCase();
    void init();
    void cleanup();
    void testApplyAndRevertRestoresOriginalState();
    void testRemoveRuleReverts();
    void testRandomizedRollbackFuzz();
    void testPidReuseDoesNotTouchNewProcess();
private:
    uint32_t childPid(int index) const;
    QProcess* m_child1{nullptr};
    QProcess* m_child2{nullptr};
};
