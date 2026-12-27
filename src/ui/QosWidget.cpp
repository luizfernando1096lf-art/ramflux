// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "QosWidget.h"
#include "core/FluxCore.h"
#include "ai/HeuristicEngine.h"
#include "shared/StartupMarker.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QPushButton>
#include <QDialog>
#include <QFormLayout>
#include <QLineEdit>
#include <QSpinBox>
#include <QDialogButtonBox>
#include <QMessageBox>
#include <QSignalBlocker>

namespace RAMFlux::UI {

static QString formatBytes(uint64_t bytes) {
    if(bytes >= 1073741824ULL) return QString("%1 GB").arg(bytes / 1073741824.0, 0, 'f', 2);
    if(bytes >= 1048576ULL) return QString("%1 MB").arg(bytes / 1048576.0, 0, 'f', 1);
    return QString("%1 KB").arg(bytes / 1024.0, 0, 'f', 0);
}

QosWidget::QosWidget(QWidget* parent) : QWidget(parent) {
    setupUI();
    m_timer = new QTimer(this);
    connect(m_timer, &QTimer::timeout, this, &QosWidget::refresh);
    m_timer->start(5000);
}

void QosWidget::setupUI() {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);

    auto* headerLayout = new QHBoxLayout;
    m_infoLabel = new QLabel("Memory QoS Enforcement");
    QFont hf = m_infoLabel->font();
    hf.setBold(true); hf.setPointSize(12);
    m_infoLabel->setFont(hf);
    headerLayout->addWidget(m_infoLabel);
    headerLayout->addStretch();
    m_enableCheck = new QCheckBox("Enabled");
    connect(m_enableCheck, &QCheckBox::toggled, this, &QosWidget::toggleEnabled);
    headerLayout->addWidget(m_enableCheck);
    auto* addBtn = new QPushButton("Add Rule");
    addBtn->setMinimumHeight(28);
    connect(addBtn, &QPushButton::clicked, this, &QosWidget::addRuleDialog);
    headerLayout->addWidget(addBtn);
    auto* removeBtn = new QPushButton("Remove Selected");
    removeBtn->setMinimumHeight(28);
    connect(removeBtn, &QPushButton::clicked, this, &QosWidget::removeSelectedRule);
    headerLayout->addWidget(removeBtn);
    auto* clearBtn = new QPushButton("Clear");
    clearBtn->setMinimumHeight(28);
    connect(clearBtn, &QPushButton::clicked, this, &QosWidget::clearAllRules);
    headerLayout->addWidget(clearBtn);
    layout->addLayout(headerLayout);

    m_statsLabel = new QLabel("Rules: 0 | Applied: 0 | Violations: 0 | Actions: 0");
    m_statsLabel->setStyleSheet("padding: 4px 0;");
    layout->addWidget(m_statsLabel);

    auto* rulesGroup = new QGroupBox("QoS Rules");
    auto* rulesLayout = new QVBoxLayout(rulesGroup);
    m_ruleTable = new QTableWidget(0, 8);
    m_ruleTable->setHorizontalHeaderLabels({
        "Pattern", "Min WS", "Max WS", "Max Commit",
        "Page Prio", "IO Prio", "Efficiency", "Kill"
    });
    m_ruleTable->horizontalHeader()->setStretchLastSection(true);
    m_ruleTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_ruleTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_ruleTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_ruleTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_ruleTable->setAlternatingRowColors(true);
    m_ruleTable->verticalHeader()->setVisible(false);
    rulesLayout->addWidget(m_ruleTable);
    layout->addWidget(rulesGroup, 1);

    auto* violGroup = new QGroupBox("Active Violations");
    auto* violLayout = new QVBoxLayout(violGroup);
    m_violationTable = new QTableWidget(0, 4);
    m_violationTable->setHorizontalHeaderLabels({"PID", "Process", "Reason", "Resolved"});
    m_violationTable->horizontalHeader()->setStretchLastSection(true);
    m_violationTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_violationTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_violationTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_violationTable->setAlternatingRowColors(true);
    m_violationTable->verticalHeader()->setVisible(false);
    violLayout->addWidget(m_violationTable);
    layout->addWidget(violGroup, 1);
}

void QosWidget::refresh() {
    markStartup("QosWidget::refresh begin");
    auto* engine = dynamic_cast<AI::HeuristicEngine*>(
        Core::FluxCore::instance().moduleManager().getModule("HeuristicEngine"));
    if(!engine) return;

    auto& qos = engine->qos();
    {
        QSignalBlocker blocker(m_enableCheck);
        m_enableCheck->setChecked(qos.isEnabled());
    }
    auto enf = qos.lastEnforcement();
    m_statsLabel->setText(QString("Rules: %1 | Applied: %2 | Violations: %3 | Actions: %4")
        .arg(enf.totalRules).arg(enf.rulesApplied).arg(enf.violationsFound).arg(enf.actionsTaken));

    auto rules = qos.rules();
    m_ruleTable->setRowCount(static_cast<int>(rules.size()));
    for(int i = 0; i < static_cast<int>(rules.size()); ++i) {
        const auto& r = rules[i];
        auto wname = QString::fromStdWString(r.processPattern);
        m_ruleTable->setItem(i, 0, new QTableWidgetItem(wname));

        auto* minItem = new QTableWidgetItem(formatBytes(r.minWorkingSetBytes));
        minItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_ruleTable->setItem(i, 1, minItem);

        auto* maxItem = new QTableWidgetItem(formatBytes(r.maxWorkingSetBytes));
        maxItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_ruleTable->setItem(i, 2, maxItem);

        auto* maxCItem = new QTableWidgetItem(formatBytes(r.maxCommitBytes));
        maxCItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_ruleTable->setItem(i, 3, maxCItem);

        auto* ppItem = new QTableWidgetItem(r.pagePriority >= 0 ? QString::number(r.pagePriority) : "-");
        ppItem->setTextAlignment(Qt::AlignCenter);
        m_ruleTable->setItem(i, 4, ppItem);

        auto* ioItem = new QTableWidgetItem(r.ioPriority >= 0 ? QString::number(r.ioPriority) : "-");
        ioItem->setTextAlignment(Qt::AlignCenter);
        m_ruleTable->setItem(i, 5, ioItem);

        auto* effItem = new QTableWidgetItem(r.efficiencyMode ? "Yes" : "No");
        effItem->setTextAlignment(Qt::AlignCenter);
        m_ruleTable->setItem(i, 6, effItem);

        auto* killItem = new QTableWidgetItem(r.killOnViolation ? "Yes" : "No");
        killItem->setTextAlignment(Qt::AlignCenter);
        m_ruleTable->setItem(i, 7, killItem);
    }

    int vcnt = static_cast<int>(enf.activeViolations.size());
    m_violationTable->setRowCount(vcnt);
    for(int i = 0; i < vcnt; ++i) {
        const auto& v = enf.activeViolations[i];
        auto* pidItem = new QTableWidgetItem(QString::number(v.pid));
        pidItem->setTextAlignment(Qt::AlignCenter);
        m_violationTable->setItem(i, 0, pidItem);
        m_violationTable->setItem(i, 1, new QTableWidgetItem(QString::fromStdWString(v.processName)));
        m_violationTable->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(v.reason)));
        auto* resItem = new QTableWidgetItem(v.resolved ? "Resolved" : "Active");
        resItem->setTextAlignment(Qt::AlignCenter);
        if(!v.resolved) resItem->setForeground(QColor("#f38ba8"));
        m_violationTable->setItem(i, 3, resItem);
    }
}

void QosWidget::toggleEnabled(bool checked) {
    auto* engine = dynamic_cast<AI::HeuristicEngine*>(
        Core::FluxCore::instance().moduleManager().getModule("HeuristicEngine"));
    if(engine) engine->qos().setEnabled(checked);
}

void QosWidget::addRuleDialog() {
    auto* engine = dynamic_cast<AI::HeuristicEngine*>(
        Core::FluxCore::instance().moduleManager().getModule("HeuristicEngine"));
    if(!engine) return;

    QDialog dlg(this);
    dlg.setWindowTitle("Add QoS Rule");
    dlg.setMinimumWidth(380);
    auto* form = new QFormLayout(&dlg);

    auto* patternEdit = new QLineEdit(&dlg);
    patternEdit->setPlaceholderText("e.g. chrome.exe or game*");
    patternEdit->setMaxLength(static_cast<int>(QoS::MemoryQoS::MAX_PATTERN_LEN));

    auto* minWsSpin = new QSpinBox(&dlg);
    minWsSpin->setRange(0, 1048576);
    minWsSpin->setSuffix(" MB");
    auto* maxWsSpin = new QSpinBox(&dlg);
    maxWsSpin->setRange(0, 1048576);
    maxWsSpin->setSuffix(" MB");
    auto* maxCommitSpin = new QSpinBox(&dlg);
    maxCommitSpin->setRange(0, 1048576);
    maxCommitSpin->setSuffix(" MB");

    auto* pagePrioSpin = new QSpinBox(&dlg);
    pagePrioSpin->setRange(-1, 7);
    pagePrioSpin->setSpecialValueText("-");
    pagePrioSpin->setValue(-1);
    auto* ioPrioSpin = new QSpinBox(&dlg);
    ioPrioSpin->setRange(-1, 3);
    ioPrioSpin->setSpecialValueText("-");
    ioPrioSpin->setValue(-1);

    auto* effCheck = new QCheckBox("Enable Efficiency Mode (EcoQoS)", &dlg);
    auto* killCheck = new QCheckBox("Kill on commit violation (critical processes are never killed)", &dlg);

    form->addRow("Process pattern:", patternEdit);
    form->addRow("Min working set (0 = off):", minWsSpin);
    form->addRow("Max working set (0 = off):", maxWsSpin);
    form->addRow("Max commit (0 = off):", maxCommitSpin);
    form->addRow("Page priority (-1 = keep):", pagePrioSpin);
    form->addRow("I/O priority (-1 = keep):", ioPrioSpin);
    form->addRow(effCheck);
    form->addRow(killCheck);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    if(auto* okBtn = buttons->button(QDialogButtonBox::Ok)) okBtn->setText("Add Rule");
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(buttons);

    if(dlg.exec() != QDialog::Accepted) return;
    const QString pattern = patternEdit->text().trimmed();
    if(pattern.size() < 2 || pattern == "*") {
        QMessageBox::warning(this, "Invalid Pattern", "Pattern must be 2-64 characters and cannot be '*'.");
        return;
    }
    QoS::QoSRule rule;
    rule.processPattern = pattern.toStdWString();
    rule.minWorkingSetBytes = static_cast<uint64_t>(minWsSpin->value()) * 1024ULL * 1024ULL;
    rule.maxWorkingSetBytes = static_cast<uint64_t>(maxWsSpin->value()) * 1024ULL * 1024ULL;
    rule.maxCommitBytes = static_cast<uint64_t>(maxCommitSpin->value()) * 1024ULL * 1024ULL;
    rule.pagePriority = pagePrioSpin->value();
    rule.ioPriority = ioPrioSpin->value();
    rule.efficiencyMode = effCheck->isChecked();
    rule.killOnViolation = killCheck->isChecked();
    rule.active = true;
    engine->qos().addRule(rule);
    refresh();
}

void QosWidget::removeSelectedRule() {
    auto* engine = dynamic_cast<AI::HeuristicEngine*>(
        Core::FluxCore::instance().moduleManager().getModule("HeuristicEngine"));
    if(!engine || !m_ruleTable->selectionModel()) return;
    const auto rows = m_ruleTable->selectionModel()->selectedRows();
    if(rows.isEmpty()) return;
    engine->qos().removeRule(static_cast<size_t>(rows.first().row()));
    refresh();
}

void QosWidget::clearAllRules() {
    auto* engine = dynamic_cast<AI::HeuristicEngine*>(
        Core::FluxCore::instance().moduleManager().getModule("HeuristicEngine"));
    if(!engine || engine->qos().rules().empty()) return;
    if(QMessageBox::question(this, "Clear QoS Rules",
            "Remove all QoS rules and revert applied priorities?") != QMessageBox::Yes) {
        return;
    }
    engine->qos().clearRules();
    refresh();
}

} // namespace RAMFlux::UI
