// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "MemoryHeatmapWidget.h"
#include <windows.h>
#include <QWheelEvent>
#include <cmath>
#include <algorithm>
#include <QToolTip>
#include <QFontMetrics>
namespace RAMFlux::UI {
MemoryHeatmapWidget::MemoryHeatmapWidget(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setMinimumSize(300, 200);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}
void MemoryHeatmapWidget::updateProcesses(const Telemetry::MemorySnapshot& snap, uint64_t totalRam) {
    m_totalRam = totalRam;
    m_totalUsed = snap.usedRam;
    m_usedPercent = totalRam > 0 ? (static_cast<double>(snap.usedRam) / totalRam) * 100.0 : 0.0;
    m_cells.clear();
    uint64_t totalWs = 0;
    for(const auto& p : snap.topProcesses) {
        totalWs += p.workingSet;
    }
    if(totalWs == 0) {
        update();
        return;
    }
    std::wstring fgName;
    if(HWND fgw = GetForegroundWindow()) {
        DWORD fgPid = 0;
        GetWindowThreadProcessId(fgw, &fgPid);
        for(const auto& p : snap.topProcesses) {
            if(p.pid == fgPid) {
                fgName = p.name;
                break;
            }
        }
    }
    for(const auto& p : snap.topProcesses) {
        if(p.workingSet == 0) continue;
        HeatmapCell cell;
        cell.pid = p.pid;
        cell.name = QString::fromStdWString(p.name);
        cell.workingSet = p.workingSet;
        cell.privateUsage = p.privateUsage;
        cell.cpuPercent = p.cpuPercent;
        cell.threadCount = p.threadCount;
        double ratio = totalRam > 0 ? static_cast<double>(p.workingSet) / totalRam : 0.0;
        cell.color = memoryColor(std::min(ratio * 4.0, 1.0));
        cell.isForeground = (p.name == fgName);
        m_cells.append(cell);
    }
    layoutCells();
    update();
}
void MemoryHeatmapWidget::setProcesses(const QVector<HeatmapCell>& cells) {
    m_cells = cells;
    layoutCells();
    update();
}
void MemoryHeatmapWidget::layoutCells() {
    if(m_cells.isEmpty()) return;
    double w = static_cast<double>(width()) - 4.0;
    double h = static_cast<double>(height()) - 4.0;
    if(w < 10 || h < 10) return;
    uint64_t maxWs = 0;
    for(const auto& c : m_cells) {
        if(c.workingSet > maxWs) maxWs = c.workingSet;
    }
    if(maxWs == 0) maxWs = 1;
    double totalArea = w * h * 0.85;
    double usedArea = 0;
    QVector<double> areas;
    for(const auto& c : m_cells) {
        double s = std::sqrt(static_cast<double>(c.workingSet) / maxWs);
        double a = std::max(900.0, std::min(s * s * 4000.0, 14400.0));
        areas.append(a);
        usedArea += a;
    }
    double scale = (usedArea > 0) ? std::sqrt(totalArea / usedArea) : 1.0;
    struct LayoutItem {
        int idx; double w; double h;
    };
    QVector<LayoutItem> items;
    for(int i = 0; i < m_cells.size(); ++i) {
        double s = std::sqrt(areas[i]) * scale;
        double cw = std::max(30.0, std::min(s, w * 0.4));
        double ch = std::max(24.0, std::min(s * 0.7, h * 0.25));
        if(cw > w * 0.45) cw = w * 0.45;
        items.append({i, cw, ch});
    }
    std::sort(items.begin(), items.end(), [](const LayoutItem& a, const LayoutItem& b) {
        return a.w * a.h > b.w * b.h;
    });
    double x = 2, y = 2;
    double rowH = 0;
    for(const auto& item : items) {
        if(x + item.w > w - 2) {
            x = 2;
            y += rowH + 4;
            rowH = 0;
        }
        if(y + item.h > h - 2) break;
        m_cells[item.idx].rect = QRectF(x, y, item.w, item.h);
        x += item.w + 4;
        if(item.h > rowH) rowH = item.h;
    }
}
static int luminance(const QColor& c) {
    return static_cast<int>(0.299 * c.red() + 0.587 * c.green() + 0.114 * c.blue());
}
static QColor textOnBg(const QColor& bg) {
    return luminance(bg) > 150 ? QColor("#1e1e2e") : QColor("#cdd6f4");
}
static QColor textOnBgSub(const QColor& bg) {
    return luminance(bg) > 150 ? QColor("#1e1e2e") : QColor("#a6adc8");
}
QColor MemoryHeatmapWidget::memoryColor(double ratio) {
    int r, g, b;
    if(ratio < 0.25) {
        double t = ratio / 0.25;
        r = static_cast<int>(69 + (208 - 69) * t);
        g = static_cast<int>(133 + (140 - 133) * t);
        b = static_cast<int>(85 + (40 - 85) * t);
    } else if(ratio < 0.5) {
        double t = (ratio - 0.25) / 0.25;
        r = static_cast<int>(208 + (186 - 208) * t);
        g = static_cast<int>(140 + (74 - 140) * t);
        b = static_cast<int>(40 + (20 - 40) * t);
    } else if(ratio < 0.75) {
        double t = (ratio - 0.5) / 0.25;
        r = static_cast<int>(186 + (173 - 186) * t);
        g = static_cast<int>(74 + (45 - 74) * t);
        b = static_cast<int>(20 + (68 - 20) * t);
    } else {
        double t = std::min((ratio - 0.75) / 0.25, 1.0);
        r = static_cast<int>(173 + (137 - 173) * t);
        g = static_cast<int>(45);
        b = static_cast<int>(68 + (92 - 68) * t);
    }
    return QColor(r, g, b);
}
void MemoryHeatmapWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor("#11111b"));
    QFont nameFont = p.font();
    nameFont.setPixelSize(10);
    nameFont.setBold(true);
    QFont valFont = p.font();
    valFont.setPixelSize(8);
    QFont headerFont = p.font();
    headerFont.setPixelSize(13);
    headerFont.setBold(true);
    p.setFont(headerFont);
    p.setPen(QColor("#cdd6f4"));
    QString header = QString("Process Heatmap — %1% used (%2 / %3 GB)")
        .arg(m_usedPercent, 0, 'f', 1)
        .arg(static_cast<double>(m_totalUsed) / (1024.0*1024*1024), 0, 'f', 2)
        .arg(static_cast<double>(m_totalRam) / (1024.0*1024*1024), 0, 'f', 2);
    p.drawText(QRectF(4, 4, static_cast<double>(width()) - 8, 22), Qt::AlignLeft | Qt::AlignVCenter, header);
    double topOffset = 30;
    for(int i = 0; i < m_cells.size(); ++i) {
        const auto& cell = m_cells[i];
        if(cell.rect.isEmpty()) continue;
        QRectF r = cell.rect;
        r.translate(0, topOffset);
        if(r.top() > height()) break;
        if(r.bottom() > height()) continue;
        if(!r.isValid()) continue;
        QColor fill = cell.color;
        if(i == m_hoveredIndex) {
            fill = fill.lighter(130);
            p.setPen(QPen(QColor("#f5c2e7"), 2));
        } else {
            p.setPen(QPen(cell.isForeground ? QColor("#f5c2e7") : QColor("#313244"), 1));
        }
        p.setBrush(fill);
        p.drawRoundedRect(r, 4, 4);
        p.setFont(nameFont);
        p.setPen(cell.isForeground ? QColor("#f5c2e7") : textOnBg(fill));
        QString label = cell.name.left(10);
        QFontMetrics fm(nameFont);
        QString elided = fm.elidedText(label, Qt::ElideRight, static_cast<int>(r.width()) - 6);
        p.drawText(r.adjusted(3, 2, -3, -2), Qt::AlignLeft | Qt::AlignTop, elided);
        p.setFont(valFont);
        p.setPen(textOnBgSub(fill));
        double wsGB = static_cast<double>(cell.workingSet) / (1024.0 * 1024 * 1024);
        QString val = QString("%1GB").arg(wsGB, 0, 'f', (wsGB < 0.01) ? 3 : (wsGB < 0.1) ? 2 : 1);
        p.drawText(r.adjusted(3, static_cast<double>(r.height()) / 2 - 2, -3, -2),
            Qt::AlignLeft | Qt::AlignVCenter, val);
    }
    if(m_cells.isEmpty()) {
        p.setFont(nameFont);
        p.setPen(QColor("#585b70"));
        p.drawText(rect(), Qt::AlignCenter, "No process data available");
    }
    p.setFont(valFont);
    p.setPen(QColor("#585b70"));
    p.drawText(QRectF(4, static_cast<double>(height()) - 18, static_cast<double>(width()) - 8, 16),
        Qt::AlignLeft, QString("Cells: %1 | Blocks sized by Working Set, colored by RAM ratio").arg(m_cells.size()));
}
void MemoryHeatmapWidget::mouseMoveEvent(QMouseEvent* event) {
    QPointF pos = event->position();
    int prevHover = m_hoveredIndex;
    m_hoveredIndex = -1;
    double topOffset = 30;
    for(int i = 0; i < m_cells.size(); ++i) {
        QRectF r = m_cells[i].rect;
        r.translate(0, topOffset);
        if(r.contains(pos)) {
            m_hoveredIndex = i;
            break;
        }
    }
    if(m_hoveredIndex != prevHover) update();
    if(m_hoveredIndex >= 0 && m_hoveredIndex < m_cells.size()) {
        const auto& c = m_cells[m_hoveredIndex];
        double wsGB = static_cast<double>(c.workingSet) / (1024.0 * 1024 * 1024);
        double privGB = static_cast<double>(c.privateUsage) / (1024.0 * 1024 * 1024);
        double pct = m_totalRam > 0 ? (static_cast<double>(c.workingSet) / m_totalRam) * 100.0 : 0.0;
        QString tip = QString("<b>%1</b> (PID: %2)%3<br>"
            "Working Set: %4 GB (%5%)<br>"
            "Private: %6 GB<br>"
            "CPU: %7% | Threads: %8")
            .arg(c.name)
            .arg(c.pid)
            .arg(c.isForeground ? " ← Foreground" : "")
            .arg(wsGB, 0, 'f', 2)
            .arg(pct, 0, 'f', 1)
            .arg(privGB, 0, 'f', 2)
            .arg(c.cpuPercent, 0, 'f', 1)
            .arg(c.threadCount);
        setToolTip(tip);
    } else {
        setToolTip("");
    }
}
void MemoryHeatmapWidget::leaveEvent(QEvent*) {
    if(m_hoveredIndex >= 0) {
        m_hoveredIndex = -1;
        update();
    }
    setToolTip("");
}
void MemoryHeatmapWidget::resizeEvent(QResizeEvent*) {
    layoutCells();
    update();
}
} // namespace RAMFlux::UI
