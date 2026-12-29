// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <string>
#include <vector>
#include <QString>
#include <QVariant>
namespace RAMFlux::IO {

struct ExportData {
    std::vector<std::pair<QString, QVariant>> settings;
    int activeProfileIndex{1};
    bool hasCustomProfile{false};
    int customCooldownMs{30000};
    bool customAutoClean{true};
    bool customAggressiveTrim{false};
    bool customGameMode{true};
    bool customLeakDetection{true};
    int customPollingIntervalMs{1000};
    int customPressureThreshold{50};
    uint64_t customStandbyThresholdMB{1024};
    uint64_t customFreeMemThresholdMB{2048};
    std::string customProfileName{"Custom"};
    struct RuleEntry {
        std::string processPattern;
        int type{0};
        uint64_t value{0};
        bool enabled{true};
        uint32_t triggerThreshold{0};
        uint32_t triggerDurationMs{0};
        int watchdogAction{0};
        std::string watchdogActionArg;
    };
    std::vector<RuleEntry> rules;
    bool qosEnabled{true};
    struct QoSEntry {
        std::string processPattern;
        uint64_t minWorkingSetBytes{0};
        uint64_t maxWorkingSetBytes{0};
        uint64_t maxCommitBytes{0};
        int pagePriority{-1};
        int ioPriority{-1};
        bool efficiencyMode{false};
        bool killOnViolation{false};
        bool active{true};
    };
    std::vector<QoSEntry> qosRules;
};

bool exportToFile(const ExportData& data, const QString& filePath);
ExportData collectExportData();
bool importFromFile(const QString& filePath, ExportData& outData);
bool applyImportData(const ExportData& data);

} // namespace RAMFlux::IO
