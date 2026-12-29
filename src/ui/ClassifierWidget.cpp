// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "ClassifierWidget.h"
#include "core/FluxCore.h"
#include "classifier/FluxClassifier.h"
#include "shared/StartupMarker.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QHeaderView>

namespace RAMFlux::UI {

static QString formatGB(double gb) {
    return QString("%1 GB").arg(gb, 0, 'f', 2);
}

ClassifierWidget::ClassifierWidget(QWidget* parent) : QWidget(parent) {
    setupUI();
    m_timer = new QTimer(this);
    connect(m_timer, &QTimer::timeout, this, &ClassifierWidget::refresh);
    m_timer->start(5000);
}

void ClassifierWidget::setupUI() {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);

    auto* headerLayout = new QHBoxLayout;
    m_infoLabel = new QLabel("Process Memory Classifier");
    QFont hf = m_infoLabel->font();
    hf.setBold(true);
    hf.setPointSize(12);
    m_infoLabel->setFont(hf);
    headerLayout->addWidget(m_infoLabel);
    headerLayout->addStretch();
    layout->addLayout(headerLayout);

    m_table = new QTableWidget(0, 8);
    m_table->setHorizontalHeaderLabels({
        "PID", "Process", "Profile", "Confidence", "Current WS",
        "Mean WS", "Growth Rate", "Recommendation"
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

void ClassifierWidget::refresh() {
    markStartup("ClassifierWidget::refresh begin");
    auto* classifier = dynamic_cast<Classifier::FluxClassifier*>(
        Core::FluxCore::instance().moduleManager().getModule("FluxClassifier"));
    if(!classifier) return;

    auto all = classifier->classifyAll();
    m_infoLabel->setText(QString("Process Memory Classifier (%1 tracked)")
        .arg(classifier->trackedProcessCount()));

    m_table->setRowCount(static_cast<int>(all.size()));
    for(int i = 0; i < static_cast<int>(all.size()); ++i) {
        const auto& c = all[i];
        auto* pidItem = new QTableWidgetItem(QString::number(c.pid));
        pidItem->setTextAlignment(Qt::AlignCenter);
        m_table->setItem(i, 0, pidItem);
        m_table->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(c.processName)));

        const char* profileName = "Unknown";
        int idx = static_cast<int>(c.profile);
        if(idx >= 0 && idx <= 4)
            profileName = Classifier::ProcessMemoryProfileNames[idx];
        auto* profItem = new QTableWidgetItem(profileName);
        profItem->setTextAlignment(Qt::AlignCenter);
        switch(c.profile) {
            case Classifier::ProcessMemoryProfile::Leaky:
                profItem->setForeground(QColor("#f38ba8")); break;
            case Classifier::ProcessMemoryProfile::Burst:
                profItem->setForeground(QColor("#f9e2af")); break;
            case Classifier::ProcessMemoryProfile::Periodic:
                profItem->setForeground(QColor("#89b4fa")); break;
            case Classifier::ProcessMemoryProfile::Steady:
                profItem->setForeground(QColor("#a6e3a1")); break;
            default: break;
        }
        m_table->setItem(i, 2, profItem);

        auto* confItem = new QTableWidgetItem(QString("%1%").arg(c.confidence * 100.0, 0, 'f', 0));
        confItem->setTextAlignment(Qt::AlignCenter);
        m_table->setItem(i, 3, confItem);

        auto* wsItem = new QTableWidgetItem(formatGB(c.currentWsGB));
        wsItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_table->setItem(i, 4, wsItem);

        auto* meanItem = new QTableWidgetItem(formatGB(c.meanWsGB));
        meanItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_table->setItem(i, 5, meanItem);

        auto* grItem = new QTableWidgetItem(QString("%1 MB/min").arg(c.growthRateMBperMin, 0, 'f', 1));
        grItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        if(c.growthRateMBperMin >= 50.0)
            grItem->setForeground(QColor("#f38ba8"));
        m_table->setItem(i, 6, grItem);

        m_table->setItem(i, 7, new QTableWidgetItem(QString::fromStdString(c.recommendation)));
    }
}

} // namespace RAMFlux::UI
