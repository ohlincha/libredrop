#pragma once
// LibreDrop main window: open a video or image, analyse it in the background, look at any frame with what was
// found in it, choose the drops that count, and see their angle, base width and volume over time.
#include <functional>
#include <optional>
#include <QFutureWatcher>
#include <QMainWindow>
#include <QDialog>
#include <QPointer>
#include <QSplitter>
#include <QElapsedTimer>
#include <QDateTime>
#include <atomic>
#include <memory>

#include "core/camera.h"
#include "core/project.h"
#include "core/thermo.h"
#include "core/report.h"
#include "core/video.h"
#include "core/users.h"

class FrameView;
class PlotWidget;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QSlider;
class QSpinBox;
class QTimer;
class QTreeWidget;
class QCheckBox;

class MainWindow : public QMainWindow {
    Q_OBJECT
    friend class Remote;   // the same actions from outside (remote.h)
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;
    class Remote* remote() const { return remote_; }
    void openFile(const QString& path);
    void openExample();   // the built-in recording (water on glass)
    // a demonstration: Measure on the simulated camera (glass), a drop recorded live, then its analysis played back
    // from the moment it touches the surface
    void runTour();

protected:
    void closeEvent(QCloseEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void buildUi();
    void open();
    void analyse();
    void cancel();
    void analysisDone();
    void exportTable();
    void exportPlot();
    void exportTableTo(const QString& file);
    void exportPlotTo(const QString& file);
    void saveCompact();
    void saveCompactTo(const QString& file, ld::CompactOptions co);
    void showFrame(int index);
    void frameReady(const QString& path, int generation, int index, const QImage& image, const std::optional<ld::Scene>& scene);
    void displayFrame(int index, const QImage& image, const std::optional<ld::Scene>& scene);
    void updateTable();
    void updatePlot();
    QList<int> chosenIds() const;
    ld::VideoOptions options() const;
    ld::Units units() const;
    void liquidChanged();
    void saveSettings() const;
    double frameTime(int index) const;
    int frameAt(double t) const;
    void setBusy(bool busy);

    class Remote* remote_ = nullptr;
    FrameView* view_ = nullptr;
    PlotWidget* plot_ = nullptr;
    QSlider* slider_ = nullptr;
    QLabel* timeLabel_ = nullptr;
    QTreeWidget* table_ = nullptr;
    QTreeWidget* soakTable_ = nullptr;
    class CompareDialog* compare_ = nullptr;
    class MeasureWindow* measure_ = nullptr;
    class InstrumentMenu* instrument_ = nullptr;   // top left: the cameras found (No camera: none), or the simulator
    class QToolBar* instrumentBar_ = nullptr;
    QAction* measureAction_ = nullptr;
    class QPushButton* measureButton_ = nullptr;
    QFutureWatcher<std::vector<ld::CameraInfo>> cameraWatcher_;
    void setCameras(const std::vector<ld::CameraInfo>& cameras);
    void updateInstrument();
    class LibraryPanel* library_ = nullptr;
    // room conditions from an attached USB thermometer (status bar; logged into the open project)
    QLabel* conditions_ = nullptr;
    QTimer* thermoTimer_ = nullptr;
    QFutureWatcher<std::vector<ld::ThermoReading>> thermoWatcher_;
    QDateTime lastConditionsLog_;
    ld::ThermoReading room_;               // the latest room reading (NaN if no sensor)
    void readConditions();
    void conditionsRead();
    class QDockWidget* libraryDock_ = nullptr;
    void newProject();
    double shownNeedlePx() const;
    void applyProjectContext();          // a project recording was opened: its liquid, evaporation, scale
    ld::Recording* currentRecording();   // the open file's entry in the project, if it is one     // soaking: angle at fixed times, sorptivity, absorption
    class QTabWidget* tabs_ = nullptr;
    class QLineEdit* soakTimes_ = nullptr;
    QDoubleSpinBox* evaporation_ = nullptr;
    ld::SoakOptions soakOptions() const;
    QLabel* soakHint_ = nullptr;           // what to do first (glass reference) / which correction is used
    class QPushButton* glassRef_ = nullptr;
    QString evaporationSource_;            // where the current liquid's evaporation value came from
    void updateSoakHint();
    void useAsGlassReference();
    void loadEvaporation();                // the current liquid's stored value
    QSplitter* split_ = nullptr;   // frame | side panel
    void fitTableWidth();
    bool panelDragged_ = false;     // the user set the divider: keep it
public:
    void openCompare(const QStringList& files, const QStringList& samples = {});   // Compare samples (with these added)
    bool openProject(const QString& dir);
    void openMeasure();   // the live camera and recording (nothing without a camera)
    void useSimulator();  // the instrument menu on Simulator (demonstrations, screenshots)
    void scaleFromNeedle();   // the open recording's needle (measured) / the needle diameter -> scale
    void openManual();        // Help ▸ Manual
private:                 // widen the side panel so every table column shows
    QLabel* checks_ = nullptr;
    QWidget* plotBox_ = nullptr;
    QDoubleSpinBox* scale_ = nullptr;
    QDoubleSpinBox* needle_ = nullptr;     // needle outer diameter (mm); 0: scale entered by hand
    QLabel* scaleSource_ = nullptr;        // where the scale comes from
    void setScaleSource(const QString& text);
    double needlePx_ = 0;                  // the needle's width in the open recording (0: not found)
    QComboBox* liquid_ = nullptr;
    QDoubleSpinBox* density_ = nullptr;
    QDoubleSpinBox* tension_ = nullptr;
    QSpinBox* step_ = nullptr;
    QCheckBox* baseByHand_ = nullptr;          // baseline set by hand in the image (kept per recording)
    std::optional<ld::Baseline> manualSurface_;   // the line drawn by hand (once dragged)
    bool reanalyse_ = false;                   // analyse again when the running analysis has stopped
    bool analysisByHand_ = false, resultByHand_ = false;
    QString analysisPath_;                     // the recording the running analysis is for
    static QString baselineKey(const QString& path);   // settings key of a recording's hand-set baseline
    // a recording's hand-set baseline (its two ends), if one is kept and sensible (w, h > 0: inside the frame)
    static std::optional<std::pair<QPointF, QPointF>> savedBaseline(const QString& path, int w, int h);
    void baselineByHandToggled(bool on);
    void baselineEdited(const ld::Baseline& b);
    void requestAnalyse();                     // analyse now, or again once the running one is cancelled
    void loadBaseline();                       // the open recording's hand-set baseline, if any
    QCheckBox* sinceContact_ = nullptr;
    QPushButton* analyseButton_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QTimer* frameTimer_ = nullptr;
    // playback: frames follow the clock (frames that can't be shown in time are skipped)
    class QToolButton* playButton_ = nullptr;
    class QComboBox* speed_ = nullptr;
    QTimer* playTimer_ = nullptr;
    QElapsedTimer playClock_;
    double playFrom_ = 0;
    void setPlaying(bool on);
    void endTourSlow();

    QString path_;
    bool isImage_ = false;
    ld::VideoInfo info_;
    // The camera's frame width, which picks the calibration: for a picture turned by its EXIF orientation the width
    // as stored (the sensor's), not as shown. One px/mm for both directions (square pixels), so a turn changes nothing else.
    int sensorW_ = 0;
    bool surfaceIsLine(const std::optional<ld::Scene>& scene) const;   // one straight surface for all that is shown
    double plusMinus(int id, double t) const;                         // of the angle of that drop at that time (NaN: not known)
    QStringList landingNotes() const;                                // why there is no angle, and what to do
    std::function<void(bool)> showVideoRows_;
    QLabel* landing_ = nullptr;
    ld::VideoResult result_;
    bool haveResult_ = false;
    ld::Units resultUnits_;
    std::shared_ptr<std::atomic<bool>> cancel_;
    QFutureWatcher<ld::VideoResult> watcher_;
    QFutureWatcher<QString> compactWatcher_;   // error text, empty when done
    int frameGeneration_ = 0;
    int lineVersion_ = 0, frameLine_ = 0;   // the baseline set by hand: changes so far; the state the picture being measured began with
    bool frameBusy_ = false;
    QElapsedTimer surfaceClock_;                   // playing: since the surface was last looked for in the whole picture
    std::optional<ld::Baseline> surfaceBefore_;    // of the last picture shown
    int pendingFrame_ = -1;
    QPointer<QDialog> manual_;
    QPointer<QDialog> methods_;                    // Help ▸ Methods and references

    // users and the usage log (mainwindow_users.cpp; as in LibreIR, LibreUVVis and LibreRaman)
public:
    static QString dataRoot();             // LIBREDROP_DATA_ROOT, else Documents/LibreDrop
    QString userFolder() const;            // <data>/<user>/<today> when someone is signed in, else <data>
    bool signedIn() const { return signedIn_; }
    void signIn(const ld::User& user);
    void signOut(const QString& how);      // "signed out", "auto sign-out"
private:
    bool signInOn() const;
    int autoSignOutMin() const;
    void applySignInSetting();
    void updateForUser();
    void reportProblem();
    void openUsageLog();
    bool busyForUsers() const;             // recording or analysing: no sign-out, counts as activity
    void idleTick();
    void autoSignOut();
    void buildUsers(class QMenu* file, QAction* before);   // the sign-in page, user chip, menu entries, idle timer
    QString projectKey() const;            // the last project, per user
    void closeMeasureWindow();             // hidden, camera freed (kept: never deleted under a running callback)
    bool loginShown() const;
    QAction* autoOutAction_ = nullptr;
    bool playWhenAnalysed_ = false;        // the example plays by itself once analysed
    bool touring_ = false;
    double tourNormalAt_ = -1;             // the tour's replay: back to normal speed (and the drop) at this time
    bool tourReplay_ = false;              // the tour's recording: played from the contact once analysed
    bool handingOver_ = false;             // a stopped recording is being opened (between recording and analysing)
    class QStackedWidget* top_ = nullptr;
    QWidget* login_ = nullptr;             // ld::gui::LoginPage
    class QToolButton* userChip_ = nullptr;
    class QMenu* userMenu_ = nullptr;
    QAction* signInAction_ = nullptr;
    QAction* usageAction_ = nullptr;
    QObject* recorder_ = nullptr;          // ld::gui::UsageRecorder
    ld::User user_;
    bool signedIn_ = false;
    bool closing_ = false;
    bool signOutPending_ = false;
    int sessions_ = 0;                     // sign-ins and sign-outs: a pending remote quit is dropped after one
    QString resumeSlug_;                   // signed out automatically: this user finds everything as they left it
    bool resumeMeasure_ = false, resumeCompare_ = false;
    void clearForNextUser();
    QDialog* warn_ = nullptr;              // "Still measuring?" a minute before the auto sign-out
    QLabel* warnText_ = nullptr;
    QTimer* idleTimer_ = nullptr;
    QElapsedTimer idleClock_, activityClock_;   // since the last input (monotonic)
};
