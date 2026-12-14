#pragma once
// Help ▸ Manual and Help ▸ Methods and references: docs/MANUAL.md (with its screenshots) and docs/METHODS.md, from
// the program's resources (works offline).
#include <QDialog>

class QTextBrowser;

class ManualWindow : public QDialog {
    Q_OBJECT
public:
    // doc: the file name in docs/ (MANUAL.md, METHODS.md)
    explicit ManualWindow(QWidget* parent = nullptr, const QString& doc = QStringLiteral("MANUAL.md"),
                          const QString& title = {});   // empty: "LibreDrop manual" (translated)
};
