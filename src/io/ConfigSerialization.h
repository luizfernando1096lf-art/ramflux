// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include "ConfigIO.h"
#include <QJsonDocument>
#include <QJsonObject>

namespace RAMFlux::IO {

// Internal keys are persisted/exported through dedicated structures, never as
// raw settings entries.
bool isInternalSettingKey(const QString& key);
// Keys that must be filtered out when applying imported settings (case-insensitive).
bool isImportBlockedSettingKey(const QString& key);

QJsonObject exportDataToJson(const ExportData& data);
bool importDataFromJson(const QJsonDocument& doc, ExportData& outData);

} // namespace RAMFlux::IO
