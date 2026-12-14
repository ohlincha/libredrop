#pragma once
// The few theme colours the sign-in page and the usage log (ported from LibreRaman) need, in LibreDrop's blue.
#include <QApplication>
#include <QColor>
#include <QPalette>
#include <QString>

namespace ld::gui {

// message boxes are left out in screenshot and test runs
inline bool dialogsEnabled() {
    return !qEnvironmentVariableIsSet("LIBREDROP_SHOT") && !qEnvironmentVariableIsSet("LIBREDROP_NO_DIALOGS");
}

namespace theme {
enum class Tone { Green };
enum class Action { Measure };
inline bool isDark() { return QApplication::palette().color(QPalette::Window).lightness() < 128; }
inline QColor toneColor(Tone) { return QColor("#2e9e5b"); }
inline QColor actionColor(Action) { return QColor("#2f7fd0"); }
inline QColor mutedText() { return isDark() ? QColor("#8f99aa") : QColor("#666666"); }
inline QColor warningText() { return isDark() ? QColor("#ff7a6e") : QColor("#d43c3c"); }
inline QString bigButtonStyle(Action a) {
    return QStringLiteral("QPushButton { background: %1; color: white; font-size: 15pt; font-weight: bold;"
                          " border: none; border-radius: 8px; padding: 6px; }"
                          " QPushButton:hover { background: %2; }"
                          " QPushButton:disabled { background: %3; color: %4; }"
                          " QPushButton:pressed { background: #2869b0; }")
        .arg(actionColor(a).name(), actionColor(a).lighter(112).name(), isDark() ? "#3a4150" : "#b8c4d4",
             isDark() ? "#7d8798" : "#eef0f4");
}
}  // namespace theme
}  // namespace ld::gui
