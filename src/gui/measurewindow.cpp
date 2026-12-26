#include "gui/say.h"
#include "measurewindow.h"
#include "core/report.h"

#include "core/video.h"

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QUrl>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QStyle>
#include <QSettings>
#include <QShortcut>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <cmath>

#include "core/image.h"
#include "core/simulate.h"
#include "frameview.h"
#include "needle.h"

// ---------------------------------------------------------------------------------------------------------------
CameraThread::CameraThread(std::unique_ptr<ld::Camera> cam, const ld::CameraMode& mode, int exposure100us, double preSeconds)
    : cam_(std::move(cam)), mode_(mode), name_(cam_->name()), exposure_(exposure100us) {
    rec_.preSeconds = preSeconds;
}

CameraThread::~CameraThread() { finish(); }

void CameraThread::finish() {
    quit_ = true;
    wait();
}

bool CameraThread::takeLatest(ld::CameraFrame* f) {
    std::lock_guard<std::mutex> l(m_);
    if (!haveLatest_) return false;
    *f = std::move(latest_);
    haveLatest_ = false;
    return true;
}

void CameraThread::startRecording(const QString& path, const QJsonObject& meta, double maxSeconds) {
    std::lock_guard<std::mutex> l(m_);
    wantStart_ = true, wantStop_ = false;
    path_ = path, meta_ = meta, maxSeconds_ = maxSeconds;
}

void CameraThread::stopRecording() {
    std::lock_guard<std::mutex> l(m_);
    wantStop_ = true;
}

void CameraThread::setExposure(int e) {
    exposure_ = e;
    exposureChanged_ = true;
}

QJsonObject CameraThread::cameraSettings() const {
    std::lock_guard<std::mutex> l(m_);
    return settings_;
}

void CameraThread::run() {
    QString err;
    if (!cam_->start(mode_, &err)) {
        emit failed(err);
        return;
    }
    cam_->applyOssilaSettings(exposure_);   // after starting: opening the stream can reset the controls
    {
        std::lock_guard<std::mutex> l(m_);
        mode_ = cam_->mode();
        for (const auto& [k, v] : cam_->settings()) settings_[k] = v;
    }
    std::vector<double> recent;   // frame times in the last second
    double lastProgress = -1;
    ld::CameraFrame f;
    while (!quit_) {
        if (exposureChanged_.exchange(false)) {
            cam_->setControl(QStringLiteral("exposure_time_absolute"), exposure_);
            std::lock_guard<std::mutex> l(m_);
            settings_[QStringLiteral("exposure_time_absolute")] = exposure_.load();
        }
        if (!cam_->grab(&f, &err)) {
            if (rec_.recording()) {
                QString e2;
                rec_.stop(&e2);
                emit recordingStopped(rec_.path(), rec_.frames(), rec_.duration(), rec_.fps(), rec_.dropped(), err);
            }
            emit failed(err);
            cam_->stop();
            return;
        }
        recent.push_back(f.t);
        while (recent.size() > 2 && recent.back() - recent.front() > 1.0) recent.erase(recent.begin());
        if (recent.size() > 1) fps_ = (recent.size() - 1) / std::max(1e-6, recent.back() - recent.front());

        bool start = false, stop = false;
        QString path;
        QJsonObject meta;
        double maxS = 0;
        {
            std::lock_guard<std::mutex> l(m_);
            std::swap(start, wantStart_);
            std::swap(stop, wantStop_);
            path = path_, meta = meta_, maxS = maxSeconds_;
        }
        if (start) {
            QString e;
            if (rec_.start(path, mode_.w, mode_.h, meta, &e)) {
                lastProgress = -1;
                emit recordingStarted();
            } else {
                emit recordingStopped(path, 0, 0, 0, 0, e);
            }
        }
        QString e;
        const bool ok = rec_.push(f, &e);
        if (rec_.recording()) {
            const double d = rec_.duration();
            if (d - lastProgress >= 0.2) {
                lastProgress = d;
                emit recordingProgress(d, rec_.frames(), rec_.dropped());
            }
            if (!ok || stop || (maxS > 0 && d >= maxS)) {
                QString e2;
                rec_.stop(&e2);
                emit recordingStopped(rec_.path(), rec_.frames(), rec_.duration(), rec_.fps(), rec_.dropped(), ok ? e2 : e);
            }
        }
        bool notify;
        {
            std::lock_guard<std::mutex> l(m_);
            notify = !haveLatest_;
            latest_ = f;
            haveLatest_ = true;
        }
        if (notify) emit frameReady();
    }
    if (rec_.recording()) {
        QString e2;
        rec_.stop(&e2);
        emit recordingStopped(rec_.path(), rec_.frames(), rec_.duration(), rec_.fps(), rec_.dropped(), e2);
    } else {
        bool never = false;   // asked for and closed before the first frame of it
        {
            std::lock_guard<std::mutex> l(m_);
            std::swap(never, wantStart_);
        }
        if (never) emit recordingStopped({}, 0, 0, 0, 0, tr("cancelled"));
    }
    cam_->stop();
}

// ---------------------------------------------------------------------------------------------------------------
namespace {

// Every video starts this long before Record was pressed (the camera's frames are kept in memory meanwhile), so the
// moment the drop touches is recorded even when Record is pressed a little late.
constexpr double kPreSeconds = 2.0;

QString shortLiquid(const QString& name) {   // "Dimethyl carbonate (DMC)" → DMC
    const int a = name.lastIndexOf(QLatin1Char('(')), b = name.lastIndexOf(QLatin1Char(')'));
    return a >= 0 && b > a + 1 ? name.mid(a + 1, b - a - 1) : name;
}

QComboBox* editableCombo(const QStringList& items) {
    auto* c = new QComboBox;
    c->setEditable(true);
    c->addItems(items);
    c->setInsertPolicy(QComboBox::NoInsert);
    return c;
}

}  // namespace

MeasureWindow::MeasureWindow(MeasureContext ctx, QWidget* parent) : QWidget(parent, Qt::Window), ctx_(std::move(ctx)) {
    setWindowTitle(tr("Measure – LibreDrop"));
    QSettings st;

    view_ = new FrameView;
    view_->setAutoZoom(false);   // the whole frame, steady; wheel/drag to look closer, double-click for all of it

    camera_ = new QComboBox;
    camera_->setObjectName(QStringLiteral("scenario"));
    cameraName_ = new QLabel;
    mode_ = new QComboBox;
    exposure_ = new QDoubleSpinBox;
    exposure_->setRange(0.1, 500);
    exposure_->setDecimals(1);
    exposure_->setSingleStep(0.1);
    exposure_->setSuffix(tr(" ms"));
    exposure_->setValue(st.value(QStringLiteral("measure/exposureMs"), 3.9).toDouble());
    exposureTip_ = (tr("Exposure time (goniometer with backlight: 3.9 ms)."));
    exposure_->setToolTip(exposureTip_);
    live_ = new QCheckBox(tr("Find drops in the live image"));
    live_->setChecked(st.value(QStringLiteral("measure/live2"), false).toBool());
    live_->setToolTip(tr("Show the surface, drop outline and angle in the live image."));

    auto* camBox = new QGroupBox(tr("Camera"));
    auto* camForm = new QFormLayout(camBox);
    auto* camRow = new QHBoxLayout;
    camera_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    camera_->setMinimumContentsLength(16);
    camRow->addWidget(camera_, 1);
    camRow->addWidget(cameraName_, 1);
    cameraLabel_ = new QLabel(tr("Camera"));
    camForm->addRow(cameraLabel_, camRow);
    camForm->addRow(tr("Size and rate"), mode_);
    camSettings_ = new QPushButton(tr("Camera settings…"));
    camSettings_->setToolTip(tr("<p>Open the camera's own settings. Goniometer: exposure −8 (3.9 ms), gain 0, gamma 72, "
                                "contrast 32, saturation 64, sharpness 0.</p>"));
    camSettings_->hide();
    connect(camSettings_, &QPushButton::clicked, this, &MeasureWindow::openCameraSettings);
    auto* expRow = new QHBoxLayout;
    expRow->addWidget(exposure_, 1);
    expRow->addWidget(camSettings_);
    camForm->addRow(tr("Exposure"), expRow);
    scaleLabel_ = new QLabel;
    scaleLabel_->setWordWrap(true);
    needle_ = new QDoubleSpinBox;
    needle_->setRange(0, 5);
    needle_->setDecimals(4);
    needle_->setSingleStep(0.01);
    needle_->setSuffix(tr(" mm"));
    needle_->setSpecialValueText(tr("not used"));
    needle_->setValue(needleDiameterMm());
    needle_->setToolTip(tr("Needle outer diameter; sets the scale from the needle in the image."));
    connect(needle_, &QDoubleSpinBox::valueChanged, this, [this](double mm) {
        setNeedleDiameterMm(mm);
        showScale();
    });
    camForm->addRow(tr("Needle Ø"), needle_);
    auto* scRow = new QHBoxLayout;
    scRow->addWidget(scaleLabel_, 1);
    camForm->addRow(tr("Scale"), scRow);
    camForm->addRow(live_);

    sample_ = editableCombo({});
    sample_->setToolTip(tr("Sample name, e.g. sheet-A."));
    side_ = editableCombo({QString(), QStringLiteral("front"), QStringLiteral("back")});
    direction_ = editableCombo({QString(), QStringLiteral("MD"), QStringLiteral("CD")});
    direction_->setToolTip(tr("Machine direction (MD) or cross direction (CD) of a paper or film"));
    liquid_ = editableCombo(ctx_.liquids);
    volume_ = new QDoubleSpinBox;
    volume_->setRange(0, 100);
    volume_->setDecimals(1);
    volume_->setSuffix(tr(" µL"));
    volume_->setSpecialValueText(tr("not noted"));
    control_ = new QCheckBox(tr("Control or reference sample (glass, PTFE, …)"));
    note_ = new QLineEdit;
    note_->setPlaceholderText(tr("notes kept with the recording"));
    side_->setCurrentText(st.value(QStringLiteral("measure/side")).toString());
    direction_->setCurrentText(st.value(QStringLiteral("measure/direction")).toString());
    liquid_->setCurrentText(st.value(QStringLiteral("measure/liquid"), ctx_.liquids.value(0)).toString());
    volume_->setValue(st.value(QStringLiteral("measure/volume"), 0).toDouble());

    auto* sampleBox = new QGroupBox(tr("Sample"));
    auto* sForm = new QFormLayout(sampleBox);
    sForm->addRow(tr("Sample"), sample_);
    auto pair = [](QWidget* first, const QString& name, QWidget* second) {   // two short fields share a line
        auto* row = new QHBoxLayout;
        row->addWidget(first, 1);
        row->addWidget(new QLabel(name));
        row->addWidget(second, 1);
        return row;
    };
    sForm->addRow(tr("Side"), pair(side_, tr("Direction"), direction_));
    sForm->addRow(tr("Liquid"), pair(liquid_, tr("Volume"), volume_));
    sForm->addRow(control_);
    sForm->addRow(tr("Note"), note_);

    maxSeconds_ = new QSpinBox;
    maxSeconds_->setRange(0, 3600);
    maxSeconds_->setSuffix(tr(" s"));
    maxSeconds_->setSpecialValueText(tr("until Stop"));
    maxSeconds_->setValue(st.value(QStringLiteral("measure/maxSeconds"), 0).toInt());
    folder_ = new QLabel;
    folder_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    folderButton_ = new QPushButton(tr("Folder…"));
    chosenKey_ = folderKey();
    chosenDir_ = st.value(chosenKey_).toString();   // empty: the default folder
    analyse_ = new QCheckBox(tr("Open and analyse when stopped"));
    analyse_->setChecked(st.value(QStringLiteral("measure/analyse"), true).toBool());
    record_ = new QPushButton(tr("● Record"));
    record_->setObjectName(QStringLiteral("record"));
    record_->setToolTip(tr("Start or stop recording (Ctrl+R)"));
    record_->setMinimumHeight(40);
    record_->setEnabled(false);

    auto* recBox = new QGroupBox(tr("Recording"));
    auto* rForm = new QFormLayout(recBox);
    name_ = new QLineEdit;
    name_->setToolTip(tr("<p>File name; if empty, made from liquid, sample, side and direction. Date and time are added.</p>"));
    nameShown_ = new QLabel;
    nameShown_->setToolTip(tr("The date and time are those when Record is pressed."));
    nameShown_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    rForm->addRow(tr("File name"), name_);
    rForm->addRow(nameShown_);   // the whole width of the panel
    for (QComboBox* c : {sample_, side_, direction_, liquid_})
        connect(c, &QComboBox::currentTextChanged, this, &MeasureWindow::updateName);
    connect(name_, &QLineEdit::textChanged, this, &MeasureWindow::updateName);
    rForm->addRow(tr("Stop"), maxSeconds_);
    auto* fRow = new QHBoxLayout;
    fRow->addWidget(folder_, 1);
    auto* fButtons = new QVBoxLayout;
    fButtons->addWidget(folderButton_);
    auto* openFolder = new QPushButton(tr("Open"));
    openFolder->setToolTip(tr("Show the folder in the file manager"));
    connect(openFolder, &QPushButton::clicked, this, [this] {
        QDir().mkpath(outputDir());
        QDesktopServices::openUrl(QUrl::fromLocalFile(outputDir()));
    });
    fButtons->addWidget(openFolder);
    fRow->addLayout(fButtons);
    rForm->addRow(tr("Save in"), fRow);
    rForm->addRow(analyse_);
    rForm->addRow(record_);

    readout_ = new QLabel;
    readout_->setObjectName(QStringLiteral("readout"));
    readout_->setTextFormat(Qt::RichText);
    status_ = new QLabel;
    status_->setObjectName(QStringLiteral("soakHint"));   // the amber/green hint style
    status_->setWordWrap(true);
    auto* help = new QLabel(tr("<p><b>How to measure</b><br>1. Backlight on, lens cap off; sample on the stage.<br>"
                               "2. Fill in the sample and liquid.<br>3. Bring the drop down; press <b>Record</b> as it "
                               "touches (the video includes the %1 s before)."
                               "<br>4. Press <b>Stop</b> when the drop has settled or soaked in.</p>")
                                .arg(kPreSeconds));
    help->setWordWrap(true);

    auto* side = new QWidget;
    auto* sl = new QVBoxLayout(side);
    sl->addWidget(camBox);
    sl->addWidget(sampleBox);
    sl->addWidget(recBox);
    sl->addWidget(status_);
    sl->addWidget(readout_);
    sl->addStretch(1);
    side->setMinimumWidth(340);

    auto* split = new QSplitter;
    auto* left = new QWidget;   // the picture, and below it (where there is width) how to measure
    auto* ll = new QVBoxLayout(left);
    ll->setContentsMargins(0, 0, 0, 0);
    ll->addWidget(view_, 1);
    ll->addWidget(help);
    split->addWidget(left);
    split->addWidget(side);
    split->setStretchFactor(0, 1);
    auto* lay = new QHBoxLayout(this);
    lay->setContentsMargins(4, 4, 4, 4);
    lay->addWidget(split);
    resize(1300, 760);
    restoreGeometry(st.value(QStringLiteral("measure/geometry")).toByteArray());

    connect(camera_, &QComboBox::activated, this, &MeasureWindow::cameraChosen);
    connect(mode_, &QComboBox::activated, this, &MeasureWindow::startCamera);
    connect(exposure_, &QDoubleSpinBox::valueChanged, this, [this](double ms) {
        if (thread_) thread_->setExposure(std::max(1, int(std::lround(ms * 10))));
    });
    connect(folderButton_, &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, tr("Save recordings in"), outputDir());
        if (!d.isEmpty()) chosenDir_ = d;
        refreshSamples();
    });
    connect(record_, &QPushButton::clicked, this, &MeasureWindow::record);
    auto* sc = new QShortcut(QKeySequence(tr("Ctrl+R")), this);
    connect(sc, &QShortcut::activated, this, &MeasureWindow::record);
    connect(&preview_, &QFutureWatcher<Preview>::finished, this, &MeasureWindow::previewDone);

    refreshSamples();
    updateName();
    useInstrument();
}

QString MeasureWindow::baseName(const QDateTime& when) const {
    QString own = name_->text().trimmed();
    for (QChar& c : own)
        if (!c.isLetterOrNumber() && c != QLatin1Char('-') && c != QLatin1Char('.') && c != QLatin1Char('_')) c = QLatin1Char('-');
    if (own.isEmpty())
        return ld::recordingName(shortLiquid(liquid_->currentText()), sample_->currentText(), side_->currentText(),
                                 direction_->currentText(), when);
    return own + when.toString(QStringLiteral("_yyyyMMdd_HHmmss"));
}

void MeasureWindow::updateName() {
    if (!name_) return;
    const QString autoBase = ld::recordingName(shortLiquid(liquid_->currentText()), sample_->currentText(), side_->currentText(),
                                               direction_->currentText(), QDateTime::currentDateTime());
    name_->setPlaceholderText(autoBase.left(autoBase.size() - 16));   // without the date and time
    nameShown_->setText(nameShown_->fontMetrics().elidedText(QStringLiteral("→ %1.mkv").arg(baseName(QDateTime::currentDateTime())),
                                                             Qt::ElideMiddle, 320));
    QPalette pal = nameShown_->palette();
    pal.setColor(QPalette::WindowText, palette().color(QPalette::PlaceholderText));
    nameShown_->setPalette(pal);
}

// The camera driver's dialog runs in an ffmpeg process that opens the camera, so the live view stops meanwhile.
void MeasureWindow::openCameraSettings() {
    if (recording_) return;
    QString err;
    auto cam = pending_ ? std::move(pending_) : ld::Camera::open(camera_->currentData().toString(), &err);
    const QStringList args = cam ? cam->settingsDialogArgs() : QStringList();
    cam.reset();
    if (args.isEmpty()) return;
    stopCamera();
    camSettings_->setEnabled(false);
    status_->setText(tr("Camera settings open: close them to go on"));
    auto* p = new QProcess(this);
    const auto resume = [this, source = source_] {   // not when Measure was closed or another camera chosen meanwhile
        camSettings_->setEnabled(true);
        if (isVisible() && source == source_) startCamera();
    };
    connect(p, &QProcess::finished, this, [p, resume] {
        p->deleteLater();
        resume();
    });
    connect(p, &QProcess::errorOccurred, this, [this, p, resume](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart) return;
        p->deleteLater();
        status_->setText(tr("Cannot start ffmpeg (%1)").arg(ld::ffmpegProgram()));
        resume();
    });
    p->start(ld::ffmpegProgram(), args);
}

MeasureWindow::~MeasureWindow() {
    stopCamera();
    preview_.waitForFinished();
}

void MeasureWindow::refreshSamples() {
    if (!recording_ && folderKey() != chosenKey_) {   // another user signed in: their folder
        chosenKey_ = folderKey();
        chosenDir_ = QSettings().value(chosenKey_).toString();
    }
    const QString cur = sample_->currentText();
    sample_->clear();
    if (ctx_.samples) sample_->addItems(ctx_.samples());
    sample_->setCurrentText(cur.isEmpty() ? QSettings().value(QStringLiteral("measure/sample")).toString() : cur);
    const bool project = ctx_.recordingsDir && !ctx_.recordingsDir().isEmpty();
    folderButton_->setVisible(!project);
    const QString full = QDir::toNativeSeparators(outputDir());
    folder_->setToolTip(full);
    folder_->setText(folder_->fontMetrics().elidedText(project ? tr("%1 (the project)").arg(full) : full, Qt::ElideMiddle, 200));
}

QString MeasureWindow::outputDir() const {
    const QString p = ctx_.recordingsDir ? ctx_.recordingsDir() : QString();
    if (!p.isEmpty()) return p;
    if (!chosenDir_.isEmpty()) return chosenDir_;
    return ctx_.defaultDir ? ctx_.defaultDir()
                           : QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).filePath(QStringLiteral("LibreDrop"));
}

// The camera chosen in the main window's instrument menu, or the simulator with its scenarios to choose from here.
void MeasureWindow::useInstrument() {
    if (recording_) return;
    stopCamera();
    pending_.reset();
    camera_->clear();
    mode_->clear();
    const MeasureContext::Instrument in = ctx_.instrument ? ctx_.instrument() : MeasureContext::Instrument{};
    const QString testing = qEnvironmentVariable("LIBREDROP_CAMERA");
    const bool simulated = testing.startsWith(QLatin1String("synth:")) || testing.startsWith(QLatin1String("sim:"));
    if (!testing.isEmpty() && (simulated || !in.simulator)) {   // (the simulator never opens a real camera)
        camera_->addItem(testing, testing);
    } else if (in.simulator) {
        for (const ld::SimSpec& p : ld::simPresets()) camera_->addItem(p.title, QStringLiteral("synth:") + p.name);
        if (QFile::exists(ld::Camera::demoId().mid(4))) camera_->addItem(tr("Example recording (water on glass)"), ld::Camera::demoId());
        camera_->setCurrentIndex(std::max(0, camera_->findData(QSettings().value(QStringLiteral("measure/scenario")).toString())));
    } else if (!in.id.isEmpty()) {
        camera_->addItem(in.name, in.id);
    }
    const bool scenarios = camera_->count() > 1;
    camera_->setVisible(scenarios);
    cameraName_->setVisible(!scenarios);
    cameraLabel_->setText(scenarios ? tr("Simulator") : tr("Camera"));
    cameraName_->setText(camera_->count() ? camera_->itemText(0) : tr("none"));
    if (camera_->count() == 0) {
        ++source_;
        readout_->clear();
        camSettings_->hide();
        view_->setFrame({}, std::nullopt, {});
        view_->setMessage(tr("Choose a camera or the simulator at the top left of the main window."));
        record_->setEnabled(false);
        return;
    }
    cameraChosen();
}

void MeasureWindow::cameraChosen() {
    if (recording_) return;
    stopCamera();
    ++source_;                                            // a preview still being worked out belongs to the old one,
    needleSeen_.clear(), needlePx_ = 0;                   // as do the scale from its needle and the readings
    hint_ = {};
    lastImage_ = {};
    readout_->clear();
    camSettings_->hide();
    showScale();
    mode_->clear();
    QString err;
    pending_ = ld::Camera::open(camera_->currentData().toString(), &err);
    if (!pending_) {
        view_->setFrame({}, std::nullopt, {});
        view_->setMessage(err);
        status_->setText(err);
        status_->setProperty("state", "todo");
        status_->style()->polish(status_);
        return;
    }
    const bool settable = !pending_->controls().empty();
    exposure_->setEnabled(settable);
    exposure_->setToolTip(settable ? exposureTip_ : pending_->settingsDialogArgs().isEmpty() ? tr("This camera's exposure cannot be set.")
                                                         : tr("Set the exposure in Camera settings…"));
    camSettings_->setVisible(!pending_->settingsDialogArgs().isEmpty());
    for (const ld::CameraMode& m : pending_->modes())
        mode_->addItem(tr("%1 × %2 at %3 fps").arg(m.w).arg(m.h).arg(m.fps, 0, 'f', m.fps == std::round(m.fps) ? 0 : 1),
                       QVariantList{m.w, m.h, m.fps});
    const QString lastMode = QSettings().value(QStringLiteral("measure/mode/") + camera_->currentData().toString()).toString();
    for (int i = 0; i < mode_->count(); ++i)
        if (mode_->itemText(i) == lastMode) mode_->setCurrentIndex(i);
    startCamera();
}

void MeasureWindow::startCamera() {
    if (recording_ || mode_->count() == 0) return;
    stopCamera();
    if (!pending_) {   // a new mode on the same camera: open it again
        QString err;
        pending_ = ld::Camera::open(camera_->currentData().toString(), &err);
        if (!pending_) {
            view_->setMessage(err);
            return;
        }
    }
    const QVariantList v = mode_->currentData().toList();
    const ld::CameraMode m{v.value(0).toInt(), v.value(1).toInt(), v.value(2).toDouble()};
    failed_ = false;
    thread_ = new CameraThread(std::move(pending_), m, std::max(1, int(std::lround(exposure_->value() * 10))), kPreSeconds);
    connect(thread_, &CameraThread::frameReady, this, &MeasureWindow::frameReady, Qt::QueuedConnection);
    connect(thread_, &CameraThread::failed, this, [this](const QString& e) {
        failed_ = true;
        status_->setText(tr("Camera stopped: %1").arg(e));
        status_->setProperty("state", "todo");
        status_->style()->polish(status_);
        if (recording_ && record_->text() == tr("Starting…"))   // the recording never started
            recordingStopped({}, 0, 0, 0, 0, e);
        record_->setEnabled(false);
    });
    connect(thread_, &CameraThread::recordingStarted, this, [this] {
        record_->setText(tr("■ Stop"));
        record_->setEnabled(true);
    });
    connect(thread_, &CameraThread::recordingProgress, this, [this](double s, int frames, int dropped) {
        status_->setText(tr("Recording: %1 s, %2 frames%3").arg(s, 0, 'f', 1).arg(frames).arg(dropped ? tr(", %1 dropped").arg(dropped) : QString()));
        status_->setProperty("state", "ok");
        status_->style()->polish(status_);
    });
    connect(thread_, &CameraThread::recordingStopped, this, &MeasureWindow::recordingStopped);
    thread_->start();
    record_->setEnabled(true);
    status_->setText(tr("Live: %1").arg(mode_->currentText()));
    status_->setProperty("state", "");
    status_->style()->polish(status_);
    saveSettings();
}

void MeasureWindow::stopCamera() {
    if (!thread_) return;
    thread_->finish();
    delete thread_;
    thread_ = nullptr;
    record_->setEnabled(false);
}

void MeasureWindow::frameReady() {
    if (!thread_) return;
    if (preview_.isRunning()) {
        previewWanted_ = true;
        return;
    }
    previewWanted_ = false;
    ld::CameraFrame f;
    if (!thread_->takeLatest(&f)) return;
    const bool analyse = live_->isChecked();
    std::function<ld::SceneOptions(int)> opts = ctx_.sceneOptions;
    const double scale = liveScale();
    const bool measureNeedle = needle_->value() > 0 && (!needleClock_.isValid() || needleClock_.elapsed() > 1000);
    if (measureNeedle) needleClock_.start();
    previewSource_ = source_;
    const bool lookSetup = !recording_ && (!setupClock_.isValid() || setupClock_.elapsed() >= 500);
    if (lookSetup) setupClock_.start();
    const double needleMm = needle_->value(), volume = volume_->value();
    double density = 0, tension = 0;   // (no liquid named: water's)
    if (const QString l = liquid_->currentText().trimmed(); !l.isEmpty() && !(ctx_.liquidValues && ctx_.liquidValues(l, &density, &tension)))
        density = tension = -1;
    const std::optional<ld::Baseline> before = surfaceClock_.isValid() && surfaceClock_.elapsed() < 1000 ? surfaceBefore_ : std::nullopt;   // (looked for anew every second)
    if (!before) surfaceClock_.start();
    preview_.setFuture(QtConcurrent::run([before, f = std::move(f), analyse, opts, scale, measureNeedle, lookSetup, needleMm, volume, density, tension]() {
        Preview p;
        p.image = QImage::fromData(f.jpeg, "JPEG").convertToFormat(QImage::Format_Grayscale8);
        if (p.image.isNull()) return p;
        const ld::GrayImage g = ld::fromQImage(p.image);
        double s = 0;
        int n = 0;
        for (int y = 0; y < g.h; y += 4)
            for (int x = 0; x < g.w; x += 4) s += g.at(x, y), ++n;
        p.mean = n ? s / n : 0;
        if (measureNeedle && p.mean > 15) p.needlePx = needleWidthPx(g, g.h / 2);
        if (lookSetup) {
            const ld::SetupView v = ld::lookAtSetup(g);
            p.setup = ld::setupHint(v, needleMm > 0 ? v.width / needleMm : scale, volume, density, tension);
        }
        if (analyse && p.mean > 15) {
            ld::SceneOptions o = opts ? opts(g.w) : ld::SceneOptions{};
            if (scale > 0) o.drop.pxPerMm = scale;
            o.drop.staticMeasurement = false;
            o.minHeightPx = std::max(o.minHeightPx, 0.015 * g.h);   // live: only drops that clearly stand up, not specks
            o.minWidthPx = std::max(o.minWidthPx, 0.03 * g.w);
            o.before = before;
            p.scene = ld::analyzeScene(g, o);
        }
        return p;
    }));
}

void MeasureWindow::previewDone() {
    if (previewSource_ != source_) return;
    const Preview p = preview_.result();
    surfaceBefore_ = p.scene && p.scene->ok && p.scene->surface.found && p.scene->drops.size() == 1 ? std::optional(p.scene->surface) : std::nullopt;
    if (!p.image.isNull()) {
        QList<int> ids;
        if (p.scene)
            for (std::size_t i = 0; i < p.scene->drops.size(); ++i) ids << int(i + 1);
        const bool newSize = p.image.size() != lastImage_.size();
        if (newSize) needleSeen_.clear(), needlePx_ = 0;
        lastImage_ = p.image;
        view_->setFrame(p.image, p.scene, ids);
        if (std::isfinite(p.needlePx)) {   // the median of the last few measurements
            needleSeen_.push_back(p.needlePx);
            if (needleSeen_.size() > 5) needleSeen_.erase(needleSeen_.begin());
            std::vector<double> v = needleSeen_;
            std::nth_element(v.begin(), v.begin() + long(v.size() / 2), v.end());
            needlePx_ = v[v.size() / 2];
            showScale();
        } else if (newSize) {
            showScale();
        }
        QStringList lines;
        if (thread_) lines << tr("%1 fps").arg(thread_->fps(), 0, 'f', 1);
        if (p.scene) {
            for (std::size_t i = 0; i < p.scene->drops.size(); ++i) {
                const ld::DropAnalysis& a = p.scene->drops[i].a;
                const ld::AngleResult* m = a.method(QStringLiteral("young-laplace"));
                if (!m || !m->ok) m = a.method(QStringLiteral("tangent"));
                if (m && m->ok && ld::usable(a))
                    lines << tr("Drop %1: θ %2° left, %3° right").arg(i + 1).arg(m->left, 0, 'f', 1).arg(m->right, 0, 'f', 1);
            }
            if (p.scene->ok && p.scene->drops.empty()) lines << tr("Surface found; no drop yet");
            else if (!p.scene->ok) lines << tr("No surface found");
        }
        readout_->setText(lines.join(QStringLiteral("<br>")));
        if (!recording_) {
            if (!hintClock_.isValid()) hintClock_.start();
            if (p.setup) hint_.update(*p.setup, hintClock_.elapsed());
            QString warn;
            if (p.mean < 15) warn = tr("The image is black: turn the backlight on, remove the lens cap or raise the exposure.");
            else if (p.mean > 245) warn = tr("The image is white: lower the exposure.");
            const double frameMs = thread_ && thread_->mode().fps > 0 ? 1000 / thread_->mode().fps : 1e9;
            if (warn.isEmpty() && exposure_->value() > frameMs)
                warn = tr("The exposure (%1 ms) is longer than a frame (%2 ms): the camera will slow down.").arg(exposure_->value()).arg(frameMs, 0, 'f', 1);
            if (warn.isEmpty()) warn = hint_.shown();
            status_->setText(warn.isEmpty() ? tr("Live: %1").arg(mode_->currentText()) : warn);
            status_->setProperty("state", warn.isEmpty() ? "" : "todo");
            status_->style()->polish(status_);
        }
    }
    if (previewWanted_) frameReady();
}

void MeasureWindow::record() {
    if (!thread_) return;
    if (recording_) {
        record_->setEnabled(false);
        record_->setText(tr("Stopping…"));
        thread_->stopRecording();
        return;
    }
    const QString dir = outputDir();
    if (!QDir().mkpath(dir)) {
        ld::gui::sayWarning(this, tr("Record"), tr("Cannot make the folder %1.").arg(dir));
        return;
    }
    const QString base = baseName(QDateTime::currentDateTime());
    QString path = QDir(dir).filePath(base + QStringLiteral(".mkv"));
    for (int k = 2; QFileInfo::exists(path); ++k) path = QDir(dir).filePath(QStringLiteral("%1_%2.mkv").arg(base).arg(k));

    QJsonObject meta, sample;
    const ld::CameraMode m = thread_->mode();
    meta[QStringLiteral("device")] = thread_->cameraName();
    meta[QStringLiteral("size")] = QStringLiteral("%1x%2").arg(m.w).arg(m.h);
    meta[QStringLiteral("fps_requested")] = m.fps;
    if (exposure_->isEnabled()) meta[QStringLiteral("exposure_100us")] = int(std::lround(exposure_->value() * 10));
    meta[QStringLiteral("controls")] = thread_->cameraSettings();
    meta[QStringLiteral("note")] = note_->text();
    meta[QStringLiteral("pre_seconds")] = kPreSeconds;
    if (const double sc = liveScale(); sc > 0) meta[QStringLiteral("px_per_mm")] = std::round(sc * 1000) / 1000;
    if (needlePx_ > 0 && needle_->value() > 0) {
        meta[QStringLiteral("needle_mm")] = needle_->value();
        meta[QStringLiteral("needle_px")] = std::round(needlePx_ * 10) / 10;
    }
    auto put = [&sample](const char* k, const QString& v) {
        if (!v.trimmed().isEmpty()) sample[QLatin1String(k)] = v.trimmed();
    };
    put("sample", sample_->currentText());
    put("side", side_->currentText());
    put("direction", direction_->currentText());
    put("liquid", shortLiquid(liquid_->currentText()));
    if (volume_->value() > 0) sample[QStringLiteral("volume_ul")] = volume_->value();
    if (control_->isChecked()) sample[QStringLiteral("control")] = true;
    meta[QStringLiteral("sample")] = sample;
    double t = 0, h = 0;
    QString sensor;
    if (ctx_.conditions && ctx_.conditions(&t, &h, &sensor)) {   // room conditions at the start (and the end, below)
        meta[QStringLiteral("temperature_c")] = std::round(t * 100) / 100;
        if (std::isfinite(h)) meta[QStringLiteral("humidity_pct")] = std::round(h * 10) / 10;
        meta[QStringLiteral("sensor")] = sensor;
    }

    recording_ = true;
    hint_ = {};
    if (ctx_.recording) ctx_.recording(true);
    recCamera_ = thread_->cameraName();
    for (QWidget* w : std::initializer_list<QWidget*>{camera_, mode_, sample_, side_, direction_, liquid_, volume_, control_, note_, maxSeconds_, folderButton_, name_})
        w->setEnabled(false);
    record_->setText(tr("Starting…"));
    record_->setEnabled(false);
    record_->setProperty("recording", true);
    record_->style()->polish(record_);
    saveSettings();
    thread_->startRecording(path, meta, maxSeconds_->value());
}

void MeasureWindow::recordingStopped(const QString& path, int frames, double seconds, double fps, int dropped, const QString& error) {
    recording_ = false;
    if (ctx_.recording) ctx_.recording(false);
    if (ctx_.logged) ctx_.logged(path, sample_->currentText(), recCamera_, frames, seconds, dropped, error);
    for (QWidget* w : std::initializer_list<QWidget*>{camera_, mode_, sample_, side_, direction_, liquid_, volume_, control_, note_, maxSeconds_, folderButton_, name_})
        w->setEnabled(true);
    record_->setText(tr("● Record"));
    record_->setEnabled(thread_ != nullptr);
    record_->setProperty("recording", false);
    record_->style()->polish(record_);
    if (!error.isEmpty()) {
        status_->setText(tr("Recording stopped: %1").arg(error));
        status_->setProperty("state", "todo");
        status_->style()->polish(status_);
        if (frames == 0) return;
    } else {
        status_->setText(tr("Saved %1 in %6: %2 frames in %3 s (%4 fps%5).")
                             .arg(QFileInfo(path).fileName()).arg(frames).arg(seconds, 0, 'f', 1).arg(fps, 0, 'f', 1)
                             .arg(dropped ? tr(", %1 dropped by the camera").arg(dropped) : QString())
                             .arg(QDir::toNativeSeparators(QFileInfo(path).absolutePath())));
        status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        status_->setProperty("state", "ok");
        status_->style()->polish(status_);
    }
    double t = 0, h = 0;
    QString sensor;
    if (ctx_.conditions && ctx_.conditions(&t, &h, &sensor)) {   // the room at the end, into the .json
        const QFileInfo fi(path);
        QFile jf(fi.dir().filePath(fi.completeBaseName() + QStringLiteral(".json")));
        if (jf.open(QIODevice::ReadOnly)) {
            QJsonObject o = QJsonDocument::fromJson(jf.readAll()).object();
            jf.close();
            o[QStringLiteral("temperature_end_c")] = std::round(t * 100) / 100;
            if (std::isfinite(h)) o[QStringLiteral("humidity_end_pct")] = std::round(h * 10) / 10;
            if (jf.open(QIODevice::WriteOnly | QIODevice::Truncate)) jf.write(QJsonDocument(o).toJson());
        }
    }
    note_->clear();
    if (ctx_.recorded) ctx_.recorded(path, analyse_->isChecked());
    refreshSamples();
    updateName();
}

void MeasureWindow::saveSettings() const {
    QSettings st;
    const QString id = camera_->currentData().toString();   // (the camera: the main window keeps it)
    if (id.startsWith(QLatin1String("synth:")) || id == ld::Camera::demoId()) st.setValue(QStringLiteral("measure/scenario"), id);
    if (mode_->count()) st.setValue(QStringLiteral("measure/mode/") + camera_->currentData().toString(), mode_->currentText());
    st.setValue(QStringLiteral("measure/exposureMs"), exposure_->value());
    st.setValue(QStringLiteral("measure/live2"), live_->isChecked());
    st.setValue(QStringLiteral("measure/sample"), sample_->currentText());
    st.setValue(QStringLiteral("measure/side"), side_->currentText());
    st.setValue(QStringLiteral("measure/direction"), direction_->currentText());
    st.setValue(QStringLiteral("measure/liquid"), liquid_->currentText());
    st.setValue(QStringLiteral("measure/volume"), volume_->value());
    st.setValue(QStringLiteral("measure/maxSeconds"), maxSeconds_->value());
    st.setValue(chosenKey_, chosenDir_);
    st.setValue(QStringLiteral("measure/analyse"), analyse_->isChecked());
    st.setValue(QStringLiteral("measure/geometry"), saveGeometry());
}

void MeasureWindow::closeEvent(QCloseEvent* e) {
    if (recording_) {
        if (QMessageBox::question(this, tr("Measure"), tr("Stop the recording and close?")) != QMessageBox::Yes) {
            e->ignore();
            return;
        }
        if (thread_) thread_->stopRecording();
        // the thread finishes the file when it stops
    }
    saveSettings();
    stopCamera();   // frees the camera for other programs
    e->accept();
}

double MeasureWindow::liveScale() const {
    if (needlePx_ > 0 && needle_->value() > 0) return needlePx_ / needle_->value();
    return ctx_.sceneOptions && !lastImage_.isNull() ? ctx_.sceneOptions(lastImage_.width()).drop.pxPerMm : 0;
}

void MeasureWindow::showScale() {
    const double sc = liveScale();
    if (needlePx_ > 0 && needle_->value() > 0) {
        scaleLabel_->setText(tr("%1 px/mm from the needle (%2 px)").arg(sc, 0, 'f', 2).arg(needlePx_, 0, 'f', 1));
        if (!lastImage_.isNull()) QSettings().setValue(QStringLiteral("scaleFor/%1").arg(lastImage_.width()), sc);
    } else {
        scaleLabel_->setText(sc > 0 ? tr("%1 px/mm (%2)").arg(sc, 0, 'f', 2).arg(needle_->value() > 0 ? tr("no needle in view yet")
                                                                                                        : tr("kept or built-in"))
                                    : tr("not set"));
    }
    view_->setPxPerMm(sc);
}
