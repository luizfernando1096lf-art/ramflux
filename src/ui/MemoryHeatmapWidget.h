// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QWidget>
#include <QTimer>
#include <QToolTip>
#include <QPainter>
#include <QMouseEvent>
#include <QVector>
#include <QRectF>
#include "telemetry/MemorySnapshot.h"
namespace RAMFlux::UI {
struct HeatmapCell {
    uint32_t pid{0};
    QString name;
    uint64_t workingSet{0};
    uint64_t privateUsage{0};
    double cpuPercent{0.0};
    uint32_t threadCount{0};
    QRectF rect;
    QColor color;
    bool isForeground{false};
};
class MemoryHeatmapWidget : public QWidget {
    Q_OBJECT
public:
    explicit MemoryHeatmapWidget(QWidget* parent = nullptr);
    void updateProcesses(const Telemetry::MemorySnapshot& snap, uint64_t totalRam);
    void setProcesses(const QVector<HeatmapCell>& cells);
protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
private:
    void layoutCells();
    static QColor memoryColor(double ratio);
    QVector<HeatmapCell> m_cells;
    int m_hoveredIndex{-1};
    uint64_t m_totalRam{0};
    uint64_t m_totalUsed{0};
    double m_usedPercent{0.0};
};
} // namespace RAMFlux::UI
