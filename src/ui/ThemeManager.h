// SPDX-License-Identifier: MIT
// Copyright (C) 2026 RAMFlux Technologies
#pragma once
#include <QString>
#include <QWidget>
namespace RAMFlux::UI {
struct ThemeColors {
    QString name;
    QString bgBase;
    QString bgSurface;
    QString bgMantle;
    QString surface0;
    QString surface1;
    QString surface2;
    QString text;
    QString subtext0;
    QString blue;
    QString green;
    QString red;
    QString yellow;
    QString mauve;
    QString teal;
    QString peach;
    QString sky;
};
class ThemeManager {
public:
    static ThemeManager& instance();
    void setTheme(int index);
    int currentThemeIndex() const;
    int themeCount() const;
    QString themeName(int index) const;
    const ThemeColors& colors() const;
    QString generateStylesheet() const;
    void applyTo(QWidget* widget) const;
    static QString buttonStyle(const QString& bg, const QString& fg, const QString& hoverBg = "");
private:
    ThemeManager();
    int m_currentIndex{0};
    ThemeColors m_themes[3];
};
} // namespace RAMFlux::UI
