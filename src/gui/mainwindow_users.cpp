// MainWindow: users and the usage log, as in LibreIR, LibreUVVis and LibreRaman. "Who is measuring?" at the start
// (File ▸ Ask who is measuring), recordings in <data>/<user>/<date>/ when no project is open, a row per sign-in in
// the usage log (File ▸ Usage log…), and a sign-out after a time without input (never while recording or analysing).
#include "mainwindow.h"

#include "gui/loginpage.h"
#include "gui/say.h"
#include "library.h"
#include "gui/usagerecorder.h"
#include "gui/usagewindow.h"
#include "gui/usertheme.h"
#include "comparedialog.h"
#include "measurewindow.h"

#include <QActionGroup>
#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QFileInfo>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

using ld::gui::LoginPage;
using ld::gui::UsageRecorder;
using ld::gui::UsageWindow;

static UsageRecorder* rec(QObject* o) { return static_cast<UsageRecorder*>(o); }

QString MainWindow::dataRoot() {
    if (const QString r = qEnvironmentVariable("LIBREDROP_DATA_ROOT"); !r.isEmpty()) return r;
    return QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).filePath(QStringLiteral("LibreDrop"));
}

QString MainWindow::projectKey() const {
    return signedIn_ ? QStringLiteral("project/") + user_.slug : QStringLiteral("project");
}

bool MainWindow::loginShown() const { return top_ && login_ && top_->currentWidget() == login_; }

void MainWindow::closeMeasureWindow() {
    if (measure_ && measure_->isVisible()) measure_->close();   // stops the camera; refreshSamples picks the folder
}

QString MainWindow::userFolder() const {
    if (!signedIn_) return dataRoot();
    return dataRoot() + QLatin1Char('/') + user_.slug + QLatin1Char('/') + QDate::currentDate().toString(Qt::ISODate);
}

bool MainWindow::signInOn() const { return QSettings().value(QStringLiteral("users/sign_in"), true).toBool(); }

int MainWindow::autoSignOutMin() const {
    return std::max(0, QSettings().value(QStringLiteral("users/auto_signout_min"), 15).toInt());
}

bool MainWindow::busyForUsers() const {
    return (measure_ && measure_->isRecording()) || watcher_.isRunning() || compactWatcher_.isRunning() ||
           (compare_ && compare_->busy()) || handingOver_ || reanalyse_;
}

void MainWindow::buildUsers(QMenu* file, QAction* before) {
    // the window's content and the sign-in page
    QWidget* main = takeCentralWidget();
    top_ = new QStackedWidget;
    auto* login = new LoginPage;
    login_ = login;
    top_->addWidget(main);
    top_->addWidget(login);
    setCentralWidget(top_);
    connect(top_, &QStackedWidget::currentChanged, this, [this] { instrumentBar_->setVisible(!loginShown()); });   // with the content
    recorder_ = new UsageRecorder(this);
    connect(login, &LoginPage::signIn, this, &MainWindow::signIn);

    // File menu: the usage log and the two settings
    usageAction_ = new QAction(tr("&Usage log…"), this);
    connect(usageAction_, &QAction::triggered, this, &MainWindow::openUsageLog);
    file->insertAction(before, usageAction_);
    usageAction_->setObjectName(QStringLiteral("usageLog"));
    signInAction_ = new QAction(tr("Ask who is measuring"), this);
    file->insertAction(before, signInAction_);
    signInAction_->setObjectName(QStringLiteral("signInSetting"));
    signInAction_->setCheckable(true);
    signInAction_->setChecked(signInOn());
    signInAction_->setToolTip(tr("Sign-in at the start, a folder per user and the usage log"));
    connect(signInAction_, &QAction::toggled, this, [this](bool on) {
        if (busyForUsers()) {
            const QSignalBlocker b(signInAction_);
            signInAction_->setChecked(!on);
            statusBar()->showMessage(tr("Wait until the recording or analysis has finished."), 8000);
            return;
        }
        QSettings().setValue(QStringLiteral("users/sign_in"), on);
        applySignInSetting();
    });
    auto* autoOut = new QMenu(tr("Sign out when idle"), file);
    file->insertMenu(before, autoOut);
    autoOutAction_ = autoOut->menuAction();
    auto* outGroup = new QActionGroup(autoOut);
    for (int min : {0, 15, 30, 60, 120}) {
        QAction* c = autoOut->addAction(min ? tr("After %1 min").arg(min) : tr("Never"));
        c->setCheckable(true);
        c->setData(min);
        outGroup->addAction(c);
        connect(c, &QAction::triggered, this, [min] { QSettings().setValue(QStringLiteral("users/auto_signout_min"), min); });
    }
    connect(autoOut, &QMenu::aboutToShow, this, [this, outGroup] {
        for (QAction* c : outGroup->actions()) c->setChecked(c->data().toInt() == autoSignOutMin());
    });

    // the signed-in user, at the right of the status bar: My folder, Report a problem, Sign out
    userChip_ = new QToolButton;
    userChip_->setObjectName(QStringLiteral("userChip"));
    userChip_->setPopupMode(QToolButton::InstantPopup);
    userChip_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    userChip_->setAutoRaise(true);
    userChip_->setToolTip(tr("Signed in: your folder, report a problem, sign out"));
    userMenu_ = new QMenu(userChip_);
    userChip_->setMenu(userMenu_);
    statusBar()->addPermanentWidget(userChip_);

    // auto sign-out: any input in the program counts as activity; a minute before, a warning with I'm still here
    qApp->installEventFilter(this);
    idleClock_.restart();
    warn_ = new QDialog(this);
    warn_->setWindowTitle(tr("Still measuring?"));
    {
        auto* wv = new QVBoxLayout(warn_);
        warnText_ = new QLabel;
        wv->addWidget(warnText_);
        auto* here = new QPushButton(tr("I'm still here"));
        here->setDefault(true);
        connect(here, &QPushButton::clicked, warn_, &QDialog::accept);
        wv->addWidget(here);
        connect(warn_, &QDialog::finished, this, [this] { idleClock_.restart(); });
    }
    activityClock_.start();
    idleTimer_ = new QTimer(this);
    connect(idleTimer_, &QTimer::timeout, this, &MainWindow::idleTick);
    idleTimer_->start(1000);

    if (signInOn() && qEnvironmentVariableIsSet("LIBREDROP_USER")) {   // tests, screenshots: signed in at the start
        const QString name = qEnvironmentVariable("LIBREDROP_USER");
        ld::UserStore s(dataRoot());
        s.load();
        ld::User u;
        if (const ld::User* found = s.findByName(name)) u = *found;
        else if (!s.add(name, {}, &u, nullptr)) u = ld::User();
        if (!u.slug.isEmpty()) signIn(u);
    }
    applySignInSetting();
}

void MainWindow::applySignInSetting() {
    ++sessions_;   // the sign-in setting changed who measures: a pending remote quit is dropped
    if (signInOn()) {
        if (!signedIn_) {
            closeMeasureWindow();
            if (compare_) compare_->close();
            top_->setCurrentWidget(login_);
            static_cast<LoginPage*>(login_)->reload(dataRoot(), tr("Goniometer"));
        }
    } else {
        if (signedIn_) {
            closeMeasureWindow();
            rec(recorder_)->signOut(QStringLiteral("signed out"));
            signedIn_ = false;
            user_ = ld::User();
        }
        warn_->hide();
        top_->setCurrentIndex(0);
    }
    updateForUser();
}

void MainWindow::clearForNextUser() {
    closeMeasureWindow();                  // the next user starts without the last one's windows and project
    if (compare_) compare_->close();
    if (library_->hasProject()) {
        library_->setProject(std::nullopt);
        libraryDock_->hide();
        libraryDock_->setProperty("hiddenForSignIn", false);
        setWindowTitle(QStringLiteral("LibreDrop"));
    }
}

void MainWindow::signIn(const ld::User& user) {
    if (signedIn_) signOut(QStringLiteral("signed out"));
    if (signedIn_ || busyForUsers()) {
        if (ld::gui::dialogsEnabled())
            QMessageBox::information(this, tr("Sign in"), tr("A recording or analysis is running. Sign in when it has finished."));
        return;
    }
    const bool resumed = !resumeSlug_.isEmpty() && resumeSlug_ == user.slug;
    resumeSlug_.clear();
    if (!resumed) clearForNextUser();
    user_ = user;
    signedIn_ = true;
    ++sessions_;
    QString e;
    if (!rec(recorder_)->signIn(dataRoot(), user.name, user.slug, user.group, &e)) {
        if (ld::gui::said() || ld::gui::dialogsEnabled()) ld::gui::sayWarning(this, tr("Usage log"), e);
        else statusBar()->showMessage(tr("Usage log: %1").arg(e), 10000);
    }
    idleClock_.restart();
    top_->setCurrentIndex(0);
    statusBar()->showMessage(resumed ? tr("Signed in again: everything is as you left it.") : tr("Signed in: %1").arg(user.name), 5000);
    updateForUser();
    if (resumed) {
        if (resumeMeasure_) openMeasure();
        if (resumeCompare_ && compare_) compare_->show();
        return;
    }
    // the user's own last project (none: no project open)
    const QString last = QSettings().value(projectKey()).toString();
    if (!last.isEmpty() && QFileInfo::exists(last + QStringLiteral("/project.json"))) openProject(last);
}

void MainWindow::signOut(const QString& how) {
    if (!signedIn_) return;
    if (busyForUsers()) {                  // never during a recording or an analysis
        if (how == QLatin1String("signed out"))
            statusBar()->showMessage(tr("Wait until the recording or analysis has finished."), 8000);
        return;
    }
    if (QApplication::activeModalWidget() && QApplication::activeModalWidget() != warn_) {   // a dialog is closing
        if (!signOutPending_) {
            signOutPending_ = true;
            QTimer::singleShot(200, this, [this, how] {
                signOutPending_ = false;
                if (how == QLatin1String("auto sign-out") && idleClock_.elapsed() < 5000)
                    return;                // back at work
                signOut(how);
            });
        }
        return;
    }
    warn_->hide();
    // After an automatic sign-out the same user signing in again finds everything as they left it (the measure
    // window with its calibration, the project); anyone else starts without it (clearForNextUser at sign-in).
    resumeSlug_ = how == QLatin1String("auto sign-out") ? user_.slug : QString();
    if (resumeSlug_.isEmpty()) {
        clearForNextUser();
    } else {                               // out of sight until this user is back; the camera is freed
        resumeMeasure_ = measure_ && measure_->isVisible();
        resumeCompare_ = compare_ && compare_->isVisible();
        closeMeasureWindow();
        if (compare_) compare_->hide();
    }
    rec(recorder_)->signOut(how);
    const QString name = user_.name;
    signedIn_ = false;
    ++sessions_;
    user_ = ld::User();
    if (signInOn()) {
        top_->setCurrentWidget(login_);
        static_cast<LoginPage*>(login_)->reload(dataRoot(), tr("Goniometer"));
    }
    statusBar()->showMessage(tr("Signed out: %1").arg(name), 5000);
    updateForUser();
}

void MainWindow::updateForUser() {
    const bool on = signInOn();
    const bool page = on && !signedIn_;    // the sign-in page is shown
    for (QAction* a : menuBar()->actions())
        if (a->text() != tr("&Help")) a->setVisible(!page);
    if (page && libraryDock_->isVisible()) {   // the project's library is shown again after sign-in
        libraryDock_->hide();
        libraryDock_->setProperty("hiddenForSignIn", true);
    } else if (!page && libraryDock_->property("hiddenForSignIn").toBool()) {
        libraryDock_->setProperty("hiddenForSignIn", false);
        libraryDock_->show();
    }
    usageAction_->setVisible(on);
    autoOutAction_->setVisible(on);
    {
        const QSignalBlocker b(signInAction_);
        signInAction_->setChecked(on);
    }
    userChip_->setVisible(on && signedIn_);
    userChip_->setText(QFontMetrics(userChip_->font()).elidedText(signedIn_ ? user_.name : QString(), Qt::ElideRight, 120));
    userMenu_->clear();
    userMenu_->addAction(tr("My folder"), this, [this] {
        const QString f = dataRoot() + QLatin1Char('/') + user_.slug;
        QDir().mkpath(f);
        QDesktopServices::openUrl(QUrl::fromLocalFile(f));
    });
    userMenu_->addAction(tr("Report a problem…"), this, &MainWindow::reportProblem);
    userMenu_->addSeparator();
    userMenu_->addAction(tr("Sign out"), this, [this] { signOut(QStringLiteral("signed out")); })
        ->setObjectName(QStringLiteral("signOut"));
}

void MainWindow::reportProblem() {
    bool ok = false;
    const QString note = QInputDialog::getMultiLineText(this, tr("Report a problem"),
                                                        tr("What went wrong? (kept in the usage log and shown to the next user)"),
                                                        {}, &ok);
    if (!ok || note.trimmed().isEmpty()) return;
    rec(recorder_)->problem(note);
    statusBar()->showMessage(tr("Problem noted in the usage log."), 5000);
}

void MainWindow::openUsageLog() {
    UsageWindow w(dataRoot(), rec(recorder_)->active() ? rec(recorder_)->row().log : QString(), this);
    w.exec();
}

void MainWindow::idleTick() {
    if (!signedIn_ || closing_ || signOutPending_) return;
    int limit = autoSignOutMin() * 60;
    if (qEnvironmentVariableIsSet("LIBREDROP_AUTO_SIGNOUT_S")) limit = qEnvironmentVariableIntValue("LIBREDROP_AUTO_SIGNOUT_S");
    const bool busy = busyForUsers();      // recording or analysing: activity
    if (busy) {
        idleClock_.restart();
        rec(recorder_)->activity();
    }
    if (limit <= 0 || busy) {
        if (warn_->isVisible()) warn_->hide();
        return;
    }
    const qint64 idle = idleClock_.elapsed() / 1000;
    if (idle >= limit) {
        autoSignOut();
    } else if (idle >= limit - 60) {
        warnText_->setText(tr("Signing out in %1 s").arg(limit - idle));
        if (!warn_->isVisible() && ld::gui::dialogsEnabled()) warn_->show();
    } else if (warn_->isVisible()) {
        warn_->hide();
    }
}

void MainWindow::autoSignOut() {
    warn_->hide();
    if (QWidget* p = QApplication::activePopupWidget()) p->close();
    for (int k = 0; k < 10; ++k) {         // dialogs left open are cancelled
        QWidget* w = QApplication::activeModalWidget();
        if (!w) break;
        if (auto* d = qobject_cast<QDialog*>(w)) d->reject();
        else w->close();
    }
    QTimer::singleShot(0, this, [this] { signOut(QStringLiteral("auto sign-out")); });
}
