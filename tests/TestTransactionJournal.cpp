// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "TestTransactionJournal.h"
#include "core/TransactionJournal.h"
#include "TestFakePlatform.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QTest>
#include <windows.h>
#include <map>
#include <stdexcept>

using namespace RAMFlux::Core;

namespace {
QSettings makeSettings() {
    return QSettings(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
}

JournalEntry processEntry(const std::wstring& scope, uint32_t pid,
    const std::wstring& name, int originalPage)
{
    JournalEntry e;
    e.id = scope + L":pid:" + std::to_wstring(pid);
    e.kind = L"process";
    e.scope = scope;
    e.pid = pid;
    e.processName = name;
    e.originalPagePriority = originalPage;
    e.pagePrioritySaved = true;
    return e;
}
} // namespace

void TestTransactionJournal::init() {
    QSettings s = makeSettings();
    s.clear();
    s.sync();
    RAMFlux::TestFake::reset();
}

void TestTransactionJournal::cleanup() {
    QSettings s = makeSettings();
    s.clear();
    s.sync();
    RAMFlux::TestFake::reset();
}

void TestTransactionJournal::testSanitizeRejectsInvalid() {
    JournalEntry out;
    JournalEntry good = processEntry(L"gamemode", 1234, L"game.exe", 5);
    QVERIFY(TransactionJournal::sanitize(good, out));

    auto bad = good; bad.kind = L"unknown";
    QVERIFY(!TransactionJournal::sanitize(bad, out));
    bad = good; bad.id.clear();
    QVERIFY(!TransactionJournal::sanitize(bad, out));
    bad = good; bad.scope.clear();
    QVERIFY(!TransactionJournal::sanitize(bad, out));
    bad = good; bad.pid = 4;
    QVERIFY(!TransactionJournal::sanitize(bad, out));
    bad = good; bad.processName.clear();
    QVERIFY(!TransactionJournal::sanitize(bad, out));
    bad = good; bad.originalPagePriority = 8;
    QVERIFY(!TransactionJournal::sanitize(bad, out));
    bad = good; bad.pagePrioritySaved = false; // no saved fields at all
    QVERIFY(!TransactionJournal::sanitize(bad, out));
    bad = good; bad.pagePrioritySaved = false;
    bad.processPrioritySaved = true; bad.originalProcessPriority = REALTIME_PRIORITY_CLASS;
    QVERIFY(!TransactionJournal::sanitize(bad, out));
    bad = good; bad.pagePrioritySaved = false;
    bad.ioPrioritySaved = true; bad.originalIoPriority = 4;
    QVERIFY(!TransactionJournal::sanitize(bad, out));
    bad = good; bad.affinitySaved = true; bad.originalAffinity = 0;
    QVERIFY(!TransactionJournal::sanitize(bad, out));

    JournalEntry fc;
    fc.id = L"gamemode:filecache"; fc.kind = L"fileCache"; fc.scope = L"gamemode";
    fc.fileCacheMin = 100; fc.fileCacheMax = 200;
    QVERIFY(TransactionJournal::sanitize(fc, out));
    fc.fileCacheMax = 0;
    QVERIFY(!TransactionJournal::sanitize(fc, out));
    fc.fileCacheMax = 200; fc.fileCacheMin = 300;
    QVERIFY(!TransactionJournal::sanitize(fc, out));

    JournalEntry cp;
    cp.id = L"miningmode:coreparking"; cp.kind = L"coreParking"; cp.scope = L"miningmode";
    cp.coreParkingMin = 50;
    QVERIFY(TransactionJournal::sanitize(cp, out));
    cp.coreParkingMin = 101;
    QVERIFY(!TransactionJournal::sanitize(cp, out));
}

void TestTransactionJournal::testAppendLoadRoundtripAndRemove() {
    QVERIFY(TransactionJournal::append(processEntry(L"gamemode", 111, L"a.exe", 5)));
    QVERIFY(TransactionJournal::append(processEntry(L"gamemode", 222, L"b.exe", 3)));
    JournalEntry fc;
    fc.id = L"gamemode:filecache"; fc.kind = L"fileCache"; fc.scope = L"gamemode";
    fc.fileCacheMin = 1; fc.fileCacheMax = 2;
    QVERIFY(TransactionJournal::append(fc));
    JournalEntry mc = processEntry(L"miningmode", 333, L"miner.exe", 5);
    QVERIFY(TransactionJournal::append(mc));
    QCOMPARE(TransactionJournal::load().size(), size_t(4));

    // Same id replaces the previous entry instead of duplicating.
    auto updated = processEntry(L"gamemode", 111, L"a.exe", 2);
    QVERIFY(TransactionJournal::append(updated));
    auto entries = TransactionJournal::load();
    QCOMPARE(entries.size(), size_t(4));
    int found = 0;
    for(const auto& e : entries) if(e.id == L"gamemode:pid:111") {
        QCOMPARE(e.originalPagePriority, 2);
        ++found;
    }
    QCOMPARE(found, 1);

    QVERIFY(TransactionJournal::remove(L"gamemode:pid:222"));
    QCOMPARE(TransactionJournal::load().size(), size_t(3));
    QCOMPARE(TransactionJournal::clearScope(L"gamemode"), 2);
    entries = TransactionJournal::load();
    QCOMPARE(entries.size(), size_t(1));
    QCOMPARE(entries[0].scope, std::wstring(L"miningmode"));
    TransactionJournal::clearAll();
    QVERIFY(TransactionJournal::load().empty());
    // The QSettings key itself is removed when the journal is empty.
    QSettings s = makeSettings();
    QVERIFY(!s.contains(TransactionJournal::SETTINGS_KEY));
}

void TestTransactionJournal::testCorruptedDataIgnored() {
    QSettings s = makeSettings();
    s.setValue(TransactionJournal::SETTINGS_KEY, "{not json");
    s.sync();
    QVERIFY(TransactionJournal::load().empty());

    QJsonObject valid;
    valid["id"] = "gamemode:pid:99";
    valid["kind"] = "process";
    valid["scope"] = "gamemode";
    valid["pid"] = 99;
    valid["name"] = "x.exe";
    valid["pagePriority"] = 5;
    valid["pageSaved"] = true;
    QJsonObject invalid;
    invalid["id"] = "bad";
    invalid["kind"] = "process";
    invalid["scope"] = "gamemode";
    invalid["pid"] = 1; // <= 4 rejected
    invalid["name"] = "x.exe";
    invalid["pageSaved"] = true;
    QJsonArray arr{valid, invalid, QJsonValue(42)};
    s.setValue(TransactionJournal::SETTINGS_KEY,
        QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact)));
    s.sync();
    const auto loaded = TransactionJournal::load();
    QCOMPARE(loaded.size(), size_t(1));
    QCOMPARE(loaded[0].pid, uint32_t(99));
}

void TestTransactionJournal::testRecoverScopesAndRetry() {
    QVERIFY(TransactionJournal::append(processEntry(L"gamemode", 10, L"a.exe", 5)));
    QVERIFY(TransactionJournal::append(processEntry(L"gamemode", 11, L"b.exe", 4)));
    QVERIFY(TransactionJournal::append(processEntry(L"miningmode", 12, L"m.exe", 5)));

    auto first = TransactionJournal::recover(L"gamemode",
        [](const JournalEntry& e, bool& restored) {
            if(e.pid == 10) { restored = true; return true; }
            return false; // keep pid 11 for retry
        });
    QCOMPARE(first.restored, 1);
    QCOMPARE(first.kept, 1);
    QCOMPARE(first.skipped, 0);
    auto entries = TransactionJournal::load();
    QCOMPARE(entries.size(), size_t(2));
    bool hasMining = false, hasRetry = false;
    for(const auto& e : entries) {
        if(e.scope == L"miningmode") hasMining = true;
        if(e.id == L"gamemode:pid:11") hasRetry = true;
    }
    QVERIFY(hasMining);
    QVERIFY(hasRetry);

    auto second = TransactionJournal::recover(L"gamemode",
        [](const JournalEntry&, bool& restored) {
            restored = false; // process gone / PID reused
            return true;
        });
    QCOMPARE(second.skipped, 1);
    QCOMPARE(second.restored, 0);
    QCOMPARE(second.kept, 0);
    QCOMPARE(TransactionJournal::load().size(), size_t(1));

    auto third = TransactionJournal::recover(L"miningmode",
        [](const JournalEntry&, bool& restored) { restored = true; return true; });
    QCOMPARE(third.restored, 1);
    QVERIFY(TransactionJournal::load().empty());
}

void TestTransactionJournal::testChaosCrashMidApplyRecovery() {
    // Simulate applying state changes to 5 processes with write-ahead journaling,
    // then "kill" the applying process after 3 applied changes. A fresh recovery
    // pass must restore every journaled original value and empty the journal.
    std::map<uint32_t, int> fakeOriginal;
    std::map<uint32_t, int> fakeCurrent;
    for(uint32_t pid = 100; pid < 105; ++pid) {
        const int original = static_cast<int>(5 - (pid - 100));
        fakeOriginal[pid] = original;
        fakeCurrent[pid] = original;
        auto entry = processEntry(L"gamemode", pid, L"w" + std::to_wstring(pid) + L".exe", original);
        // Write-ahead: journal BEFORE mutating (always persisted).
        QVERIFY(TransactionJournal::append(entry));
        if(pid < 103) { // crash after 3 applied changes; pids 103/104 only journaled
            fakeCurrent[pid] = 1;
        }
    }
    // Reload from persisted storage as the next process start would.
    QCOMPARE(TransactionJournal::load().size(), size_t(5));
    const auto result = TransactionJournal::recover(L"gamemode",
        [&](const JournalEntry& e, bool& restored) {
            auto it = fakeOriginal.find(e.pid);
            if(it == fakeOriginal.end()) return true; // gone
            if(fakeCurrent[e.pid] != it->second) {
                fakeCurrent[e.pid] = it->second; // restore
            }
            restored = true;
            return true;
        });
    QCOMPARE(result.restored, 5);
    QCOMPARE(result.kept, 0);
    for(const auto& [pid, original] : fakeOriginal) {
        QCOMPARE(fakeCurrent[pid], original);
    }
    QVERIFY(TransactionJournal::load().empty());
}

void TestTransactionJournal::testRealRecoveryDeadAliveAndFileCache() {
    // Dead PID: OpenProcess fails and fake isProcessRunning returns false -> skipped/dropped.
    QVERIFY(TransactionJournal::append(processEntry(L"gamemode", 424242, L"dead.exe", 5)));
    // Fake-alive PID: OpenProcess fails but isProcessRunning returns true -> kept for retry.
    RAMFlux::TestFake::FakeProcess alive;
    alive.pid = 0x7FFFFF00u;
    alive.name = L"alive.exe";
    RAMFlux::TestFake::addProcess(alive);
    QVERIFY(TransactionJournal::append(processEntry(L"gamemode", alive.pid, L"alive.exe", 5)));
    // File cache entry: stub setSystemFileCacheSize returns false -> kept.
    JournalEntry fc;
    fc.id = L"gamemode:filecache"; fc.kind = L"fileCache"; fc.scope = L"gamemode";
    fc.fileCacheMin = 1; fc.fileCacheMax = 2;
    QVERIFY(TransactionJournal::append(fc));

    const auto result = recoverPendingTransactions(L"gamemode");
    QCOMPARE(result.skipped, 1);
    QCOMPARE(result.kept, 2);
    QCOMPARE(result.restored, 0);
    QCOMPARE(TransactionJournal::load().size(), size_t(2));
}

void TestTransactionJournal::testHandlerExceptionKeepsEntry() {
    QVERIFY(TransactionJournal::append(processEntry(L"gamemode", 55, L"x.exe", 5)));
    const auto result = TransactionJournal::recover(L"gamemode",
        [](const JournalEntry&, bool&) -> bool {
            throw std::runtime_error("boom");
        });
    QCOMPARE(result.kept, 1);
    QCOMPARE(TransactionJournal::load().size(), size_t(1));
}
