#pragma once
// A message of the program: a box, or, during a command from outside (remote.h), the answer to that command.
#include <QMessageBox>

namespace ld::gui {
inline QString*& said() { static QString* s = nullptr; return s; }
inline void sayInfo(QWidget* w, const QString& title, const QString& text) { if (said()) *said() = text; else QMessageBox::information(w, title, text); }
inline void sayWarning(QWidget* w, const QString& title, const QString& text) { if (said()) *said() = text; else QMessageBox::warning(w, title, text); }
}  // namespace ld::gui
