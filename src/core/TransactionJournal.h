// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace RAMFlux::Core {

// Write-ahead journal of process/system state changes made by GameMode and
// MiningMode. Entries are persisted before the change is applied so a crash or
// forced termination mid-apply can be recovered on the next startup.
struct JournalEntry {
    std::wstring id;      // unique key, e.g. "gamemode:pid:1234"
    std::wstring kind;    // "process" | "fileCache" | "coreParking"
    std::wstring scope;   // "gamemode" | "miningmode"
    uint32_t pid{0};
    std::wstring processName;
    int originalPagePriority{5};
    bool pagePrioritySaved{false};
    uint32_t originalProcessPriority{0};
    bool processPrioritySaved{false};
    int originalIoPriority{1};
    bool ioPrioritySaved{false};
    uint64_t originalAffinity{0};
    bool affinitySaved{false};
    uint64_t fileCacheMin{0};
    uint64_t fileCacheMax{0};
    uint32_t coreParkingMin{0};
};

struct RecoveryResult {
    int restored{0};
    int skipped{0};
    int kept{0};
    int total() const { return restored + skipped + kept; }
};

class TransactionJournal {
public:
    static constexpr const char* SETTINGS_KEY = "transactionJournal";
    static constexpr size_t MAX_ENTRIES = 512;

    // All operations read/write the shared QSettings INI (RAMFlux/RAMFlux) and
    // are thread-safe within the process.
    static std::vector<JournalEntry> load();
    static bool append(const JournalEntry& entry);
    static bool remove(const std::wstring& id);
    static int clearScope(const std::wstring& scope);
    static void clearAll();

    // Validates untrusted persisted data. Rejects unknown kinds/scopes, invalid
    // PIDs, out-of-range priorities and entries without any saved field.
    static bool sanitize(const JournalEntry& in, JournalEntry& out);

    // Calls handler(entry, restored) for every entry of the given scope.
    // Returning true resolves the entry (removed from the journal); handler
    // sets `restored` to true if the original state was restored, false if the
    // entry was safely skipped (process gone or PID reused). Returning false
    // keeps the entry for a later retry. Other scopes are left untouched.
    static RecoveryResult recover(const std::wstring& scope,
        const std::function<bool(const JournalEntry&, bool& restored)>& handler);

private:
    static bool saveEntries(const std::vector<JournalEntry>& entries);
};

// Real-system recovery for a scope. Uses the journal handler above with
// PID+name verification (PID reuse safe) and NtApi/Win32 to restore state.
RecoveryResult recoverPendingTransactions(const std::wstring& scope);

} // namespace RAMFlux::Core
