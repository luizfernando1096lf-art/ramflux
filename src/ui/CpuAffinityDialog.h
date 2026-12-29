// SPDX-License-Identifier: MIT
// Copyright (C) 2025 RAMFlux Technologies
#pragma once
#include <QDialog>
#include <QCheckBox>
#include <QVBoxLayout>
#include <cstdint>
#include <vector>
#include <windows.h>
namespace RAMFlux::UI {
class CpuAffinityDialog : public QDialog {
    Q_OBJECT
public:
    explicit CpuAffinityDialog(uint32_t cpuCount, DWORD_PTR currentMask, QWidget* parent = nullptr);
    DWORD_PTR selectedMask() const { return m_selectedMask; }
private:
    void setupUI(uint32_t cpuCount, DWORD_PTR currentMask);
    std::vector<QCheckBox*> m_checks;
    DWORD_PTR m_selectedMask{0};
};
} // namespace RAMFlux::UI
