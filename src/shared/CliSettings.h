// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QString>

namespace RAMFlux::Cli {

// Parses 0-5 or a profile name (case-insensitive). Returns -1 when invalid.
int findProfileIndex(const QString& value);
bool isBoolSettingKey(const QString& key);
bool parseBoolSetting(const QString& value, bool& out);
bool parseClampedIntSetting(const QString& key, const QString& value, int& out);
bool isInternalConfigKey(const QString& key);
QString canonicalSettingKey(const QString& keyLower);

} // namespace RAMFlux::Cli
