// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#include "ThemeManager.h"
#include <QApplication>
namespace RAMFlux::UI {
ThemeManager::ThemeManager() {
    m_themes[0] = {
        "Catppuccin Mocha",
        "#11111b", "#1e1e2e", "#181825",
        "#313244", "#45475a", "#585b70",
        "#cdd6f4", "#a6adc8",
        "#89b4fa", "#a6e3a1", "#f38ba8", "#f9e2af",
        "#cba6f7", "#94e2d5", "#fab387", "#74c7ec"
    };
    m_themes[1] = {
        "Catppuccin Latte",
        "#eff1f5", "#e6e9ef", "#dce0e8",
        "#ccd0da", "#bcc0cc", "#acb0be",
        "#383a4a", "#4c4f69",
        "#1e66f5", "#40a02b", "#d20f39", "#df8e1d",
        "#8839ef", "#179299", "#fe640b", "#04a5e5"
    };
    m_themes[2] = {
        "Nord",
        "#161822", "#242933", "#2e3440",
        "#434c5e", "#616e88", "#81a1c1",
        "#eceff4", "#d8dee9",
        "#81a1c1", "#a3be8c", "#bf616a", "#ebcb8b",
        "#b48ead", "#88c0d0", "#d08770", "#8fbcbb"
    };
}
ThemeManager& ThemeManager::instance() {
    static ThemeManager inst;
    return inst;
}
void ThemeManager::setTheme(int index) {
    if (index >= 0 && index < 3) {
        m_currentIndex = index;
    }
}
int ThemeManager::currentThemeIndex() const { return m_currentIndex; }
int ThemeManager::themeCount() const { return 3; }
QString ThemeManager::themeName(int index) const {
    if (index >= 0 && index < 3) return m_themes[index].name;
    return {};
}
const ThemeColors& ThemeManager::colors() const { return m_themes[m_currentIndex]; }
QString ThemeManager::generateStylesheet() const {
    const auto& c = m_themes[m_currentIndex];
    return QString(R"(
        QMainWindow, QDialog { background-color: %1; }
        QTabWidget::pane { background-color: %2; border: none; }
        QTabBar::tab {
            background-color: %3; color: %7;
            padding: 8px 16px; border: none; border-right: 1px solid %4;
            font-size: 12px;
        }
        QTabBar::tab:selected { background-color: %2; color: %6; }
        QTabBar::tab:hover { background-color: %4; color: %6; }
        QMenuBar { background-color: %3; color: %6; border-bottom: 1px solid %4; }
        QMenuBar::item:selected { background-color: %4; }
        QMenu { background-color: %2; color: %6; border: 1px solid %4; }
        QMenu::item:selected { background-color: %4; }
        QStatusBar { background-color: %3; color: %7; border-top: 1px solid %4; }
        QGroupBox {
            color: %6; border: 1px solid %4; border-radius: 6px; margin-top: 12px; padding-top: 16px;
        }
        QGroupBox::title { subcontrol-origin: margin; padding: 0 8px; }
        QLabel { color: %6; background: transparent; }
        QTableWidget {
            background-color: %2; color: %6; border: 1px solid %4;
            border-radius: 6px; gridline-color: %4;
        }
        QTableWidget::item { padding: 4px 8px; }
        QTableWidget::item:alternate { background-color: %3; }
        QTableWidget::item:selected { background-color: %4; }
        QHeaderView::section {
            background-color: %1; color: %7;
            border: none; border-bottom: 1px solid %4; padding: 6px 8px; font-weight: bold;
        }
        QPushButton {
            background-color: %4; color: %6; border: none; border-radius: 4px;
            padding: 5px 14px; min-height: 24px;
        }
        QPushButton:hover { background-color: %5; }
        QPushButton:pressed { background-color: %3; }
        QPushButton:disabled { color: %7; background-color: %3; }
        QComboBox {
            background-color: %2; color: %6; border: 1px solid %4; border-radius: 4px;
            padding: 4px 8px; min-height: 24px;
        }
        QComboBox:hover { border-color: %5; }
        QComboBox::drop-down { border: none; width: 24px; }
        QComboBox::down-arrow { image: none; }
        QComboBox QAbstractItemView {
            background-color: %2; color: %6; border: 1px solid %4; selection-background-color: %4;
        }
        QSpinBox, QDoubleSpinBox, QLineEdit {
            background-color: %2; color: %6; border: 1px solid %4; border-radius: 4px;
            padding: 3px 6px; min-height: 22px;
        }
        QSpinBox:focus, QDoubleSpinBox:focus, QLineEdit:focus { border-color: %5; }
        QSpinBox::up-button, QDoubleSpinBox::up-button { border: none; background: transparent; }
        QSpinBox::down-button, QDoubleSpinBox::down-button { border: none; background: transparent; }
        QCheckBox, QRadioButton { color: %6; spacing: 6px; }
        QCheckBox::indicator, QRadioButton::indicator {
            width: 16px; height: 16px; border: 1px solid %4; border-radius: 3px;
            background-color: %2;
        }
        QCheckBox::indicator:checked { background-color: %8; border-color: %8; }
        QCheckBox::indicator:hover, QRadioButton::indicator:hover { border-color: %5; }
        QProgressBar {
            background-color: %3; border: 1px solid %4; border-radius: 4px; text-align: center;
            min-height: 18px;
        }
        QProgressBar::chunk { background-color: %8; border-radius: 3px; }
        QScrollBar:vertical {
            background: %2; width: 10px; margin: 0; border: none;
        }
        QScrollBar::handle:vertical {
            background: %4; min-height: 30px; border-radius: 5px;
        }
        QScrollBar::handle:vertical:hover { background: %5; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
        QScrollBar:horizontal {
            background: %2; height: 10px; margin: 0; border: none;
        }
        QScrollBar::handle:horizontal {
            background: %4; min-width: 30px; border-radius: 5px;
        }
        QScrollBar::handle:horizontal:hover { background: %5; }
        QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
        QPlainTextEdit, QTextEdit {
            background-color: %1; color: %6; border: 1px solid %4; border-radius: 4px;
        }
        QToolTip {
            background-color: %2; color: %6; border: 1px solid %4; padding: 4px 8px;
        }
        QScrollArea { background: transparent; border: none; }
        QScrollArea > QWidget > QWidget { background: transparent; }
    )").arg(c.bgBase, c.bgSurface, c.bgMantle, c.surface0, c.surface1, c.text, c.subtext0, c.blue);
}
void ThemeManager::applyTo(QWidget* widget) const {
    widget->setStyleSheet(generateStylesheet());
}
QString ThemeManager::buttonStyle(const QString& bg, const QString& fg, const QString& hoverBg) {
    QString hb = hoverBg.isEmpty() ? bg : hoverBg;
    return QString(
        "QPushButton { background-color: %1; color: %2; border: none; border-radius: 4px; padding: 4px 12px; }"
        "QPushButton:hover { background-color: %3; }"
    ).arg(bg, fg, hb);
}
} // namespace RAMFlux::UI
