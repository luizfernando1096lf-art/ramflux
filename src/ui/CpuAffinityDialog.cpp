// SPDX-License-Identifier: MIT
// Copyright (C) 2025 RAMFlux Technologies
#include "CpuAffinityDialog.h"
#include <QHBoxLayout>
#include <QPushButton>
#include <QLabel>
#include <QGroupBox>
#include <QScrollArea>
namespace RAMFlux::UI {
CpuAffinityDialog::CpuAffinityDialog(uint32_t cpuCount, DWORD_PTR currentMask, QWidget* parent)
    : QDialog(parent) {
    setupUI(cpuCount, currentMask);
}
void CpuAffinityDialog::setupUI(uint32_t cpuCount, DWORD_PTR currentMask) {
    setWindowTitle("Select CPU Affinity");
    setMinimumSize(400, 300);
    resize(500, 400);
    auto* mainLayout = new QVBoxLayout(this);
    auto* scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    auto* content = new QWidget();
    auto* grid = new QVBoxLayout(content);
    auto* headerLabel = new QLabel(QString("Select which CPU cores this process may use (%1 logical cores detected)").arg(cpuCount));
    headerLabel->setWordWrap(true);
    grid->addWidget(headerLabel);
    auto* selectAllBtn = new QPushButton("Select All");
    auto* clearAllBtn = new QPushButton("Clear All");
    auto* btnRow = new QHBoxLayout();
    btnRow->addWidget(selectAllBtn);
    btnRow->addWidget(clearAllBtn);
    btnRow->addStretch();
    grid->addLayout(btnRow);
    auto* coresGroup = new QGroupBox("CPU Cores");
    auto* coresLayout = new QVBoxLayout(coresGroup);
    const int coresPerRow = 8;
    QHBoxLayout* rowLayout = nullptr;
    for(uint32_t i = 0; i < cpuCount; ++i) {
        if(i % coresPerRow == 0) {
            rowLayout = new QHBoxLayout();
            coresLayout->addLayout(rowLayout);
        }
        auto* check = new QCheckBox(QString("CPU %1").arg(i));
        check->setChecked((currentMask & (static_cast<DWORD_PTR>(1) << i)) != 0);
        m_checks.push_back(check);
        rowLayout->addWidget(check);
    }
    grid->addWidget(coresGroup);
    grid->addStretch();
    scrollArea->setWidget(content);
    mainLayout->addWidget(scrollArea);
    auto* bottomRow = new QHBoxLayout();
    auto* okBtn = new QPushButton("OK");
    auto* cancelBtn = new QPushButton("Cancel");
    bottomRow->addStretch();
    bottomRow->addWidget(okBtn);
    bottomRow->addWidget(cancelBtn);
    mainLayout->addLayout(bottomRow);
    connect(selectAllBtn, &QPushButton::clicked, this, [this]() {
        for(auto* c : m_checks) c->setChecked(true);
    });
    connect(clearAllBtn, &QPushButton::clicked, this, [this]() {
        for(auto* c : m_checks) c->setChecked(false);
    });
    connect(okBtn, &QPushButton::clicked, this, [this]() {
        m_selectedMask = 0;
        for(size_t i = 0; i < m_checks.size(); ++i) {
            if(m_checks[i]->isChecked())
                m_selectedMask |= (static_cast<DWORD_PTR>(1) << i);
        }
        if(m_selectedMask == 0) m_selectedMask = 1;
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
}
} // namespace RAMFlux::UI
