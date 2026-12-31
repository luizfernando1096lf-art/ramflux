// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "core/TransactionJournal.h"
#include "core/Logger.h"
#include "ntapi/FluxNTAPI.h"
#include "shared/ProcessUtils.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QString>
#include <windows.h>
#include <algorithm>
#include <mutex>

namespace RAMFlux::Core {
namespace {
std::mutex& journalMutex() {
    static std::mutex m;
    return m;
}

bool validKind(const std::wstring& kind) {
    return kind == L"process" || kind == L"fileCache" || kind == L"coreParking";
}

bool validProcessPriority(uint32_t p) {
    return p == IDLE_PRIORITY_CLASS || p == BELOW_NORMAL_PRIORITY_CLASS
        || p == NORMAL_PRIORITY_CLASS || p == ABOVE_NORMAL_PRIORITY_CLASS
        || p == HIGH_PRIORITY_CLASS;
}

QJsonObject entryToJson(const JournalEntry& e) {
    QJsonObject o;
    o["id"] = QString::fromStdWString(e.id);
    o["kind"] = QString::fromStdWString(e.kind);
    o["scope"] = QString::fromStdWString(e.scope);
    o["pid"] = static_cast<double>(e.pid);
    o["name"] = QString::fromStdWString(e.processName);
    o["pagePriority"] = e.originalPagePriority;
    o["pageSaved"] = e.pagePrioritySaved;
    o["processPriority"] = static_cast<double>(e.originalProcessPriority);
    o["processSaved"] = e.processPrioritySaved;
    o["ioPriority"] = e.originalIoPriority;
    o["ioSaved"] = e.ioPrioritySaved;
    o["affinity"] = static_cast<double>(e.originalAffinity);
    o["affinitySaved"] = e.affinitySaved;
    o["fileCacheMin"] = static_cast<double>(e.fileCacheMin);
    o["fileCacheMax"] = static_cast<double>(e.fileCacheMax);
    o["coreParkingMin"] = static_cast<int>(e.coreParkingMin);
    return o;
}

bool entryFromJson(const QJsonObject& o, JournalEntry& e) {
    JournalEntry raw;
    raw.id = o.value("id").toString().toStdWString();
    raw.kind = o.value("kind").toString().toStdWString();
    raw.scope = o.value("scope").toString().toStdWString();
    const double pid = o.value("pid").toDouble(0.0);
    raw.pid = (pid > 0.0 && pid <= 4294967295.0) ? static_cast<uint32_t>(pid) : 0;
    raw.processName = o.value("name").toString().toStdWString();
    raw.originalPagePriority = o.value("pagePriority").toInt(5);
    raw.pagePrioritySaved = o.value("pageSaved").toBool(false);
    const double procPrio = o.value("processPriority").toDouble(0.0);
    raw.originalProcessPriority = (procPrio > 0.0 && procPrio <= 4294967295.0)
        ? static_cast<uint32_t>(procPrio) : 0;
    raw.processPrioritySaved = o.value("processSaved").toBool(false);
    raw.originalIoPriority = o.value("ioPriority").toInt(1);
    raw.ioPrioritySaved = o.value("ioSaved").toBool(false);
    const double aff = o.value("affinity").toDouble(0.0);
    raw.originalAffinity = (aff > 0.0) ? static_cast<uint64_t>(aff) : 0;
    raw.affinitySaved = o.value("affinitySaved").toBool(false);
    const double fmin = o.value("fileCacheMin").toDouble(0.0);
    const double fmax = o.value("fileCacheMax").toDouble(0.0);
    raw.fileCacheMin = (fmin > 0.0) ? static_cast<uint64_t>(fmin) : 0;
    raw.fileCacheMax = (fmax > 0.0) ? static_cast<uint64_t>(fmax) : 0;
    raw.coreParkingMin = static_cast<uint32_t>(
        std::max(0, o.value("coreParkingMin").toInt(0)));
    return TransactionJournal::sanitize(raw, e);
}

std::vector<JournalEntry> loadUnlocked() {
    std::vector<JournalEntry> out;
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
    const QByteArray raw = s.value(TransactionJournal::SETTINGS_KEY).toString().toUtf8();
    if(raw.isEmpty()) return out;
    const auto doc = QJsonDocument::fromJson(raw);
    if(!doc.isArray()) return out;
    for(const auto& v : doc.array()) {
        if(static_cast<int>(out.size()) >= static_cast<int>(TransactionJournal::MAX_ENTRIES)) break;
        if(!v.isObject()) continue;
        JournalEntry e;
        if(!entryFromJson(v.toObject(), e)) continue;
        // Replace duplicate ids with the newest value.
        auto it = std::find_if(out.begin(), out.end(),
            [&](const JournalEntry& x) { return x.id == e.id; });
        if(it != out.end()) *it = e;
        else out.push_back(std::move(e));
    }
    return out;
}

bool saveUnlocked(const std::vector<JournalEntry>& entries) {
    QJsonArray arr;
    for(const auto& e : entries) arr.append(entryToJson(e));
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "RAMFlux", "RAMFlux");
    if(arr.isEmpty()) {
        s.remove(TransactionJournal::SETTINGS_KEY);
    } else {
        s.setValue(TransactionJournal::SETTINGS_KEY,
            QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact)));
    }
    s.sync();
    return s.status() == QSettings::NoError;
}
} // namespace

bool TransactionJournal::sanitize(const JournalEntry& in, JournalEntry& out) {
    if(in.id.empty() || in.id.size() > 160) return false;
    if(in.scope.empty() || in.scope.size() > 64) return false;
    if(!validKind(in.kind)) return false;
    JournalEntry e = in;
    if(e.kind == L"process") {
        if(e.pid <= 4) return false;
        if(e.processName.empty() || e.processName.size() > 260) return false;
        if(e.pagePrioritySaved && (e.originalPagePriority < 0 || e.originalPagePriority > 7))
            return false;
        if(e.processPrioritySaved && !validProcessPriority(e.originalProcessPriority))
            return false;
        if(e.ioPrioritySaved && (e.originalIoPriority < 0 || e.originalIoPriority > 3))
            return false;
        if(e.affinitySaved && e.originalAffinity == 0) return false;
        if(!e.pagePrioritySaved && !e.processPrioritySaved
            && !e.ioPrioritySaved && !e.affinitySaved) return false;
    } else if(e.kind == L"fileCache") {
        if(e.fileCacheMax == 0 || e.fileCacheMin > e.fileCacheMax) return false;
    } else if(e.kind == L"coreParking") {
        if(e.coreParkingMin > 100) return false;
    }
    out = std::move(e);
    return true;
}

std::vector<JournalEntry> TransactionJournal::load() {
    std::lock_guard<std::mutex> lock(journalMutex());
    return loadUnlocked();
}

bool TransactionJournal::append(const JournalEntry& entry) {
    JournalEntry clean;
    if(!sanitize(entry, clean)) return false;
    std::lock_guard<std::mutex> lock(journalMutex());
    auto entries = loadUnlocked();
    auto it = std::find_if(entries.begin(), entries.end(),
        [&](const JournalEntry& x) { return x.id == clean.id; });
    if(it != entries.end()) {
        *it = clean;
    } else {
        if(entries.size() >= MAX_ENTRIES) return false;
        entries.push_back(std::move(clean));
    }
    return saveUnlocked(entries);
}

bool TransactionJournal::remove(const std::wstring& id) {
    std::lock_guard<std::mutex> lock(journalMutex());
    auto entries = loadUnlocked();
    const auto before = entries.size();
    entries.erase(std::remove_if(entries.begin(), entries.end(),
        [&](const JournalEntry& x) { return x.id == id; }), entries.end());
    if(entries.size() == before) return true;
    return saveUnlocked(entries);
}

int TransactionJournal::clearScope(const std::wstring& scope) {
    std::lock_guard<std::mutex> lock(journalMutex());
    auto entries = loadUnlocked();
    const int before = static_cast<int>(entries.size());
    entries.erase(std::remove_if(entries.begin(), entries.end(),
        [&](const JournalEntry& x) { return x.scope == scope; }), entries.end());
    const int removed = before - static_cast<int>(entries.size());
    if(removed > 0) saveUnlocked(entries);
    return removed;
}

void TransactionJournal::clearAll() {
    std::lock_guard<std::mutex> lock(journalMutex());
    saveUnlocked({});
}

bool TransactionJournal::saveEntries(const std::vector<JournalEntry>& entries) {
    std::lock_guard<std::mutex> lock(journalMutex());
    return saveUnlocked(entries);
}

RecoveryResult TransactionJournal::recover(const std::wstring& scope,
    const std::function<bool(const JournalEntry&, bool& restored)>& handler)
{
    RecoveryResult result;
    std::lock_guard<std::mutex> lock(journalMutex());
    auto entries = loadUnlocked();
    std::vector<JournalEntry> remaining;
    remaining.reserve(entries.size());
    for(const auto& e : entries) {
        if(e.scope != scope) {
            remaining.push_back(e);
            continue;
        }
        bool restored = false;
        bool resolved = false;
        if(handler) {
            try {
                resolved = handler(e, restored);
            } catch(...) {
                resolved = false;
            }
        }
        if(!resolved) {
            result.kept++;
            remaining.push_back(e);
        } else if(restored) {
            result.restored++;
        } else {
            result.skipped++;
        }
    }
    saveUnlocked(remaining);
    return result;
}

RecoveryResult recoverPendingTransactions(const std::wstring& scope) {
    return TransactionJournal::recover(scope,
        [](const JournalEntry& e, bool& restored) -> bool {
            restored = false;
            if(e.kind == L"fileCache") {
                restored = NtApi::setSystemFileCacheSize(e.fileCacheMin, e.fileCacheMax);
                return restored;
            }
            if(e.kind == L"coreParking") {
                restored = NtApi::setCoreParkingMinCores(e.coreParkingMin);
                return restored;
            }
            HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_SET_INFORMATION
                | PROCESS_VM_READ, FALSE, e.pid);
            if(!h) {
                // Gone: nothing to restore. Alive but inaccessible: keep for retry.
                return !NtApi::isProcessRunning(e.pid);
            }
            if(!ProcessUtils::verifyProcessName(h, e.processName)) {
                CloseHandle(h);
                return true; // PID reused by a different process: do not touch it.
            }
            bool ok = true;
            if(e.pagePrioritySaved) {
                if(!NtApi::setProcessPagePriority(h, e.originalPagePriority)) ok = false;
            }
            if(e.processPrioritySaved) {
                if(SetPriorityClass(h, e.originalProcessPriority) == 0) ok = false;
            }
            if(e.ioPrioritySaved) {
                if(!NtApi::setProcessIoPriority(h,
                    static_cast<uint32_t>(e.originalIoPriority))) ok = false;
            }
            if(e.affinitySaved) {
                if(SetProcessAffinityMask(h,
                    static_cast<DWORD_PTR>(e.originalAffinity)) == 0) ok = false;
            }
            CloseHandle(h);
            restored = ok;
            return ok;
        });
}

} // namespace RAMFlux::Core
