#pragma once

#include "retopologizer/engines/iremesher_engine.hpp"
#include "retopologizer/eval/mesh_stats.hpp"
#include "retopologizer/mesh.hpp"

#include <memory>
#include <vector>

#include <QFutureWatcher>
#include <QMainWindow>
#include <QString>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QProgressDialog;
class QPushButton;
class QSpinBox;
class QDragEnterEvent;
class QDropEvent;
class UpdateChecker;
struct UpdateInfo;

class MeshView;

// Result of a background remesh job, delivered back to the UI thread.
struct RemeshOutcome {
    bool ok = false;
    bool repaired = false;
    retopo::Mesh mesh;
    retopo::MeshStats stats;
    retopo::MeshStats inputStats;
    int attempts = 0;
    double score = 0.0;
    double seconds = 0.0;
    int targetQuads = 0;
    QString engineName;
    QString diagnostics;
    QString summary;
    QString repairSummary;
};

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);

    // Loads an OBJ, updating the viewer and labels. Returns false on failure.
    // When showErrors is false, failures are reported via the log/return value
    // instead of a modal dialog (used by the headless screenshot mode).
    bool loadMesh(const QString& path, bool showErrors = true);

    // Runs the pipeline synchronously (used for screenshot/automation).
    void runRemeshBlocking();

    // When false, errors are logged instead of shown as modal dialogs. Used by
    // headless screenshot/automation so a failure never blocks on a dialog.
    void setInteractive(bool interactive) { m_interactive = interactive; }

    void setTargetQuads(int quads);
    MeshView* meshView() const { return m_view; }

    // Writes the last remesh report to `path`. Returns false if there is no
    // result or the file cannot be written. Used by the Save report button and
    // by headless automation.
    bool writeReport(const QString& path);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    void buildUi();
    retopo::RemeshParams currentParams() const;
    void startRemesh();
    void handleOutcome(const RemeshOutcome& outcome);
    void updateInputLabels();
    void updateQualityLabels(const RemeshOutcome& outcome);
    void setBusy(bool busy);
    void openFile();
    void saveFile();
    void saveReport();
    void browseEnginePath();
    void checkForUpdates();
    void handleUpdateCheck(const UpdateInfo& info);
    void downloadUpdate(const UpdateInfo& info);
    void showResultView(bool showResult);
    void log(const QString& text);

    MeshView* m_view = nullptr;

    QSpinBox* m_targetQuads = nullptr;
    QComboBox* m_modelType = nullptr;
    QComboBox* m_engine = nullptr;
    QLineEdit* m_enginePath = nullptr;
    QDoubleSpinBox* m_adaptivity = nullptr;
    QDoubleSpinBox* m_anisotropy = nullptr;
    QDoubleSpinBox* m_sharpEdge = nullptr;
    QCheckBox* m_repairCheck = nullptr;

    QPushButton* m_openButton = nullptr;
    QPushButton* m_saveButton = nullptr;
    QPushButton* m_reportButton = nullptr;
    QPushButton* m_remeshButton = nullptr;
    QPushButton* m_showOriginalButton = nullptr;
    QPushButton* m_showResultButton = nullptr;
    QPushButton* m_updateButton = nullptr;
    QLabel* m_versionLabel = nullptr;

    QLabel* m_inputLabel = nullptr;
    QLabel* m_qualityLabel = nullptr;
    QLabel* m_engineLabel = nullptr;
    QPlainTextEdit* m_log = nullptr;
    QProgressBar* m_progress = nullptr;

    retopo::Mesh m_inputMesh;
    retopo::Mesh m_resultMesh;
    QString m_inputPath;
    RemeshOutcome m_lastOutcome;

    bool m_hasInput = false;
    bool m_hasResult = false;
    bool m_running = false;
    bool m_interactive = true;
    bool m_updateChecking = false;

    UpdateChecker* m_updates = nullptr;
    QProgressDialog* m_updateProgress = nullptr;
    QFutureWatcher<RemeshOutcome>* m_watcher = nullptr;
};
