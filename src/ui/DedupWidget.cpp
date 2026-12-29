// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "DedupWidget.h"
#include "core/FluxCore.h"
#include "ai/HeuristicEngine.h"
#include "dedup/MemoryDedup.h"
#include "telemetry/FluxTelemetry.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QDateTime>

namespace RAMFlux::UI {

DedupWidget::DedupWidget(QWidget* parent) : QWidget(parent) {
    setupUI();
    m_timer = new QTimer(this);
    connect(m_timer, &QTimer::timeout, this, &DedupWidget::refreshData);
    m_timer->start(3000);
}

void DedupWidget::setupUI() {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);

    auto* headerLayout = new QHBoxLayout;
    m_infoLabel = new QLabel("Memory Deduplication - Detection Scanner (no pages shared)");
    QFont hf = m_infoLabel->font();
    hf.setBold(true);
    hf.setPointSize(12);
    m_infoLabel->setFont(hf);
    headerLayout->addWidget(m_infoLabel);
    headerLayout->addStretch();
    m_scanBtn = new QPushButton("Scan Now");
    m_scanBtn->setMinimumHeight(30);
    connect(m_scanBtn, &QPushButton::clicked, this, &DedupWidget::onScanNow);
    headerLayout->addWidget(m_scanBtn);
    layout->addLayout(headerLayout);

    m_noticeLabel = new QLabel(
        "Detection-only preview: RAMFlux does not share or reclaim pages today "
        "(real COW dedup is planned for v3.0). Estimates are upper bounds from "
        "sampled pages, not recovered memory. Use Clean/Standby tools to reclaim RAM.");
    m_noticeLabel->setWordWrap(true);
    m_noticeLabel->setStyleSheet("color: #f9e2af; padding: 2px 4px;");
    layout->addWidget(m_noticeLabel);

    auto* statsLayout = new QHBoxLayout;
    m_savingsLabel = new QLabel("Potential estimate (detection-only, not reclaimed): -");
    m_savingsLabel->setWordWrap(true);
    m_savingsLabel->setStyleSheet("font-size: 12px; font-weight: bold; padding: 4px;");
    statsLayout->addWidget(m_savingsLabel);
    m_lastScanLabel = new QLabel("Last scan: —");
    m_lastScanLabel->setStyleSheet("color: #585b70; padding: 4px;");
    statsLayout->addWidget(m_lastScanLabel);
    layout->addLayout(statsLayout);

    m_table = new QTableWidget;
    m_table->setColumnCount(6);
    m_table->setHorizontalHeaderLabels({
        "PID", "Process", "Pages Scanned", "Zero Pages",
        "Duplicate Pages", "Est. Potential"
    });
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setAlternatingRowColors(true);
    m_table->verticalHeader()->setVisible(false);
    layout->addWidget(m_table, 1);
}

void DedupWidget::refreshData() {
    auto* engine = dynamic_cast<AI::HeuristicEngine*>(
        Core::FluxCore::instance().moduleManager().getModule("HeuristicEngine"));
    if(!engine) return;
    auto report = engine->dedup().lastReport();
    if(!report.scanned) return;

    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - report.lastScan).count();
    m_lastScanLabel->setText(QString("Last scan: %1s ago").arg(elapsed));

    auto fmtPotential = [](double bytes) -> QString {
        const double mb = bytes / (1024.0 * 1024.0);
        if(mb >= 1024.0) return QString("%1 GB").arg(mb / 1024.0, 0, 'f', 2);
        return QString("%1 MB").arg(mb, 0, 'f', 1);
    };
    m_savingsLabel->setText(QString("Potential estimate (detection-only, not reclaimed): %1 identical pages | %2 zero pages")
        .arg(fmtPotential(static_cast<double>(report.totalEstimatedSavingsBytes)),
             fmtPotential(static_cast<double>(report.totalZeroPagePotentialBytes))));

    m_table->setRowCount(static_cast<int>(report.processStats.size()));
    for(int i = 0; i < static_cast<int>(report.processStats.size()); ++i) {
        const auto& ps = report.processStats[i];
        auto* pidItem = new QTableWidgetItem(QString::number(ps.pid));
        pidItem->setTextAlignment(Qt::AlignCenter);
        m_table->setItem(i, 0, pidItem);
        m_table->setItem(i, 1, new QTableWidgetItem(QString::fromStdWString(ps.name)));
        auto* scannedItem = new QTableWidgetItem(QString::number(ps.totalPagesScanned));
        scannedItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_table->setItem(i, 2, scannedItem);
        auto* zeroItem = new QTableWidgetItem(QString::number(ps.zeroPages));
        zeroItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        if(ps.zeroRatio > 0.3)
            zeroItem->setForeground(QColor("#f9e2af"));
        m_table->setItem(i, 3, zeroItem);
        auto* dupItem = new QTableWidgetItem(QString::number(ps.duplicatePages));
        dupItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        if(ps.duplicatePages > 0)
            dupItem->setForeground(QColor("#a6e3a1"));
        m_table->setItem(i, 4, dupItem);
        double psMB = static_cast<double>(ps.estimatedSavingsBytes) / (1024.0 * 1024.0);
        auto* saveItem = new QTableWidgetItem(QString("%1 MB").arg(psMB, 0, 'f', 1));
        saveItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        if(psMB >= 50.0)
            saveItem->setForeground(QColor("#a6e3a1"));
        m_table->setItem(i, 5, saveItem);
    }
}

void DedupWidget::onScanNow() {
    auto* engine = dynamic_cast<AI::HeuristicEngine*>(
        Core::FluxCore::instance().moduleManager().getModule("HeuristicEngine"));
    if(!engine) return;
    auto* telemetry = dynamic_cast<Telemetry::FluxTelemetry*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxTelemetry"));
    if(!telemetry) return;
    auto snap = telemetry->lastSnapshot();
    engine->dedup().scan(snap);
    refreshData();
}

} // namespace RAMFlux::UI
