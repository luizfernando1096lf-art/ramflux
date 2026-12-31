// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "StandbyWidget.h"
#include "core/FluxCore.h"
#include "ai/HeuristicEngine.h"
#include "ntapi/FluxNTAPI.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QStringList>

namespace RAMFlux::UI {

static QString formatBytes(uint64_t bytes) {
    if(bytes >= 1073741824ULL) return QString("%1 GB").arg(bytes / 1073741824.0, 0, 'f', 2);
    if(bytes >= 1048576ULL) return QString("%1 MB").arg(bytes / 1048576.0, 0, 'f', 1);
    if(bytes >= 1024ULL) return QString("%1 KB").arg(bytes / 1024.0, 0, 'f', 0);
    return QString("%1 B").arg(bytes);
}

StandbyWidget::StandbyWidget(QWidget* parent) : QWidget(parent) {
    setupUI();
    m_timer = new QTimer(this);
    connect(m_timer, &QTimer::timeout, this, &StandbyWidget::refresh);
    m_timer->start(5000);
}

void StandbyWidget::setupUI() {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    auto* group = new QGroupBox(tr("Standby Memory by Process"));
    auto* groupLayout = new QVBoxLayout(group);

    auto* headerLayout = new QHBoxLayout;
    m_infoLabel = new QLabel(tr("Processes with standby cache allocations"));
    m_infoLabel->setStyleSheet("font-weight: bold; font-size: 12px;");
    headerLayout->addWidget(m_infoLabel);
    headerLayout->addStretch();
    m_statsLabel = new QLabel;
    headerLayout->addWidget(m_statsLabel);
    groupLayout->addLayout(headerLayout);

    m_priorityLabel = new QLabel(tr("Standby priority buckets: unavailable"));
    m_priorityLabel->setWordWrap(true);
    m_priorityLabel->setStyleSheet("font-size: 11px; color: #a6adc8;");
    groupLayout->addWidget(m_priorityLabel);

    m_table = new QTableWidget(0, 5);
    m_table->setHorizontalHeaderLabels({
        tr("PID"), tr("Process"), tr("Standby"), tr("Working Set"), tr("Confidence")
    });
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setAlternatingRowColors(true);
    m_table->verticalHeader()->setVisible(false);
    groupLayout->addWidget(m_table);
    layout->addWidget(group);
}

void StandbyWidget::refresh() {
    uint32_t buckets[8]{};
    if(NtApi::standbyPriorityDistribution(buckets)) {
        const uint64_t pageSize = 4096ULL;
        QStringList parts;
        for(int i = 0; i < 8; ++i) {
            parts << QString("P%1: %2").arg(i).arg(formatBytes(buckets[i] * pageSize));
        }
        m_priorityLabel->setText(
            tr("Standby priority buckets (0 = lowest, purge command only clears P0; idle demote/trim moves eligible pages to P0): %1")
                .arg(parts.join(", ")));
    } else {
        m_priorityLabel->setText(tr("Standby priority buckets: unavailable"));
    }
    auto* engine = dynamic_cast<AI::HeuristicEngine*>(
        Core::FluxCore::instance().moduleManager().getModule("HeuristicEngine"));
    if(!engine) return;
    auto report = engine->currentReport().standby;
    if(!report.hasRealData) return;

    m_statsLabel->setText(QString("%1 processes, %2 tracked")
        .arg(report.trackedProcesses)
        .arg(formatBytes(report.totalTrackedBytes)));

    m_table->setRowCount(static_cast<int>(report.topProcesses.size()));
    for(int i = 0; i < static_cast<int>(report.topProcesses.size()); ++i) {
        const auto& p = report.topProcesses[i];
        auto* pidItem = new QTableWidgetItem(QString::number(p.pid));
        pidItem->setTextAlignment(Qt::AlignCenter);
        m_table->setItem(i, 0, pidItem);
        m_table->setItem(i, 1, new QTableWidgetItem(QString::fromStdWString(p.name)));

        auto* sbItem = new QTableWidgetItem(formatBytes(p.standbyBytes));
        sbItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        if(p.standbyBytes >= 512ULL * 1024 * 1024)
            sbItem->setForeground(QColor("#f9e2af"));
        else if(p.standbyBytes >= 256ULL * 1024 * 1024)
            sbItem->setForeground(QColor("#a6e3a1"));
        m_table->setItem(i, 2, sbItem);

        auto* wsItem = new QTableWidgetItem(formatBytes(p.workingSet));
        wsItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_table->setItem(i, 3, wsItem);

        auto* confItem = new QTableWidgetItem(QString("%1%").arg(static_cast<int>(p.confidence * 100.0)));
        confItem->setTextAlignment(Qt::AlignCenter);
        m_table->setItem(i, 4, confItem);
    }
}

} // namespace RAMFlux::UI
