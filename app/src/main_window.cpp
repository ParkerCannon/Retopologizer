#include "main_window.hpp"
#include "mesh_view.hpp"
#include "update_checker.hpp"

#include "retopologizer/engines/autoremesher_engine.hpp"
#include "retopologizer/engines/external_command_engine.hpp"
#include "retopologizer/io/obj_io.hpp"
#include "retopologizer/pipeline/remesh_pipeline.hpp"

#include <QtConcurrent/QtConcurrentRun>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QProgressDialog>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QStatusBar>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <chrono>
#include <fstream>

namespace {

RemeshOutcome runJob(const retopo::Mesh& input, const retopo::RemeshParams& params,
    bool repairInput, const QString& engineMode, const QString& enginePath)
{
    RemeshOutcome outcome;
    const auto start = std::chrono::steady_clock::now();

    std::vector<std::unique_ptr<retopo::IRemesherEngine>> owned;
    std::vector<retopo::IRemesherEngine*> engines;

    auto addAuto = [&]() {
        owned.push_back(std::make_unique<retopo::AutoRemesherEngine>());
        engines.push_back(owned.back().get());
    };
    auto addInstant = [&](bool required) {
        const std::string exe = retopo::findEngineExecutable(
            enginePath.toStdString(),
            { "Instant Meshes.exe", "InstantMeshes.exe", "instant-meshes.exe",
                "instant_meshes.exe", "Instant Meshes", "instant-meshes" });
        if (exe.empty()) {
            if (required) {
                outcome.ok = false;
                outcome.diagnostics = QStringLiteral(
                    "Instant Meshes executable not found. Set an engine path or place "
                    "InstantMeshes.exe next to Retopologizer.");
            }
            return !required;
        }
        owned.push_back(std::make_unique<retopo::ExternalCommandEngine>(
            "instant-meshes", exe, retopo::instantMeshesDefaultArgs()));
        engines.push_back(owned.back().get());
        return true;
    };

    if (engineMode == QStringLiteral("instant-meshes")) {
        if (!addInstant(true))
            return outcome;
    } else {
        addAuto();
        if (engineMode == QStringLiteral("auto-fallback"))
            addInstant(false);
    }

    retopo::PipelineOptions options;
    options.params = params;
    options.repairInput = repairInput;
    const auto pipeline = retopo::runPipeline(engines, input, options);

    outcome.seconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - start)
                          .count();
    outcome.ok = pipeline.result.ok;
    outcome.repaired = pipeline.repaired;
    outcome.mesh = pipeline.result.mesh;
    outcome.stats = retopo::computeStats(outcome.mesh);
    outcome.inputStats = retopo::computeStats(input);
    outcome.attempts = pipeline.attempts;
    outcome.score = pipeline.score;
    outcome.targetQuads = params.targetQuads;
    outcome.engineName = QString::fromStdString(pipeline.engineName);
    outcome.diagnostics = QString::fromStdString(pipeline.result.diagnostics);
    outcome.summary = QString::fromStdString(pipeline.summary);
    outcome.repairSummary = QString::fromStdString(pipeline.repairSummary);
    return outcome;
}

} // namespace

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
{
    buildUi();
    setWindowTitle(QStringLiteral("Retopologizer"));
    resize(1280, 820);
}

void MainWindow::buildUi()
{
    auto* splitter = new QSplitter(Qt::Horizontal, this);

    // ---------------------------------------------------------------- left panel
    auto* panel = new QWidget(splitter);
    panel->setObjectName(QStringLiteral("panel"));
    auto* panelLayout = new QVBoxLayout(panel);
    panelLayout->setContentsMargins(14, 14, 14, 14);
    panelLayout->setSpacing(12);

    auto* fileGroup = new QGroupBox(QStringLiteral("Mesh"), panel);
    auto* fileLayout = new QVBoxLayout(fileGroup);
    auto* fileButtons = new QHBoxLayout();
    m_openButton = new QPushButton(QStringLiteral("Open OBJ…"), fileGroup);
    m_saveButton = new QPushButton(QStringLiteral("Save OBJ…"), fileGroup);
    m_saveButton->setEnabled(false);
    m_reportButton = new QPushButton(QStringLiteral("Save report…"), fileGroup);
    m_reportButton->setEnabled(false);
    fileButtons->addWidget(m_openButton);
    fileButtons->addWidget(m_saveButton);
    fileButtons->addWidget(m_reportButton);
    fileLayout->addLayout(fileButtons);
    m_inputLabel = new QLabel(QStringLiteral("No mesh loaded"), fileGroup);
    m_inputLabel->setWordWrap(true);
    fileLayout->addWidget(m_inputLabel);
    panelLayout->addWidget(fileGroup);

    auto* paramsGroup = new QGroupBox(QStringLiteral("Parameters"), panel);
    auto* form = new QFormLayout(paramsGroup);
    m_targetQuads = new QSpinBox(paramsGroup);
    m_targetQuads->setRange(20, 2000000);
    m_targetQuads->setSingleStep(100);
    m_targetQuads->setValue(10000);
    form->addRow(QStringLiteral("Target quads"), m_targetQuads);

    m_modelType = new QComboBox(paramsGroup);
    m_modelType->addItem(QStringLiteral("Organic"));
    m_modelType->addItem(QStringLiteral("Hard surface"));
    form->addRow(QStringLiteral("Model type"), m_modelType);

    m_engine = new QComboBox(paramsGroup);
    m_engine->addItem(QStringLiteral("AutoRemesher"), QStringLiteral("autoremesher"));
    m_engine->addItem(QStringLiteral("Auto + Instant Meshes fallback"),
        QStringLiteral("auto-fallback"));
    m_engine->addItem(QStringLiteral("Instant Meshes (external)"),
        QStringLiteral("instant-meshes"));
    m_engine->setToolTip(QStringLiteral(
        "AutoRemesher is the built-in engine. Instant Meshes is used only when "
        "an InstantMeshes executable is found (or selected)."));
    form->addRow(QStringLiteral("Engine"), m_engine);

    auto* enginePathRow = new QWidget(paramsGroup);
    auto* enginePathLayout = new QHBoxLayout(enginePathRow);
    enginePathLayout->setContentsMargins(0, 0, 0, 0);
    m_enginePath = new QLineEdit(enginePathRow);
    m_enginePath->setPlaceholderText(QStringLiteral("InstantMeshes.exe (optional)"));
    auto* browseEngine = new QPushButton(QStringLiteral("Browse…"), enginePathRow);
    enginePathLayout->addWidget(m_enginePath, 1);
    enginePathLayout->addWidget(browseEngine);
    form->addRow(QStringLiteral("Engine path"), enginePathRow);

    m_adaptivity = new QDoubleSpinBox(paramsGroup);
    m_adaptivity->setRange(0.0, 1.0);
    m_adaptivity->setSingleStep(0.05);
    m_adaptivity->setValue(0.0);
    m_adaptivity->setToolTip(QStringLiteral(
        "Curvature-adaptive density. 0 is uniform and predictable; higher values "
        "can under-produce at low target counts."));
    form->addRow(QStringLiteral("Adaptivity"), m_adaptivity);

    m_anisotropy = new QDoubleSpinBox(paramsGroup);
    m_anisotropy->setRange(0.0, 1.0);
    m_anisotropy->setSingleStep(0.05);
    m_anisotropy->setValue(1.0);
    form->addRow(QStringLiteral("Anisotropy"), m_anisotropy);

    m_sharpEdge = new QDoubleSpinBox(paramsGroup);
    m_sharpEdge->setRange(0.0, 180.0);
    m_sharpEdge->setSingleStep(5.0);
    m_sharpEdge->setValue(90.0);
    form->addRow(QStringLiteral("Sharp edge °"), m_sharpEdge);

    m_repairCheck = new QCheckBox(QStringLiteral("Clean input"), paramsGroup);
    m_repairCheck->setChecked(true);
    m_repairCheck->setToolTip(QStringLiteral(
        "Weld split-seam vertices and drop degenerate/duplicate faces before "
        "remeshing. Clean meshes pass through untouched."));
    form->addRow(QString(), m_repairCheck);
    panelLayout->addWidget(paramsGroup);

    m_remeshButton = new QPushButton(QStringLiteral("Remesh It"), panel);
    m_remeshButton->setObjectName(QStringLiteral("remeshButton"));
    m_remeshButton->setEnabled(false);
    m_remeshButton->setMinimumHeight(42);
    panelLayout->addWidget(m_remeshButton);

    m_progress = new QProgressBar(panel);
    m_progress->setRange(0, 0); // indeterminate
    m_progress->setTextVisible(false);
    m_progress->setFixedHeight(6);
    m_progress->hide();
    panelLayout->addWidget(m_progress);

    auto* viewGroup = new QGroupBox(QStringLiteral("View"), panel);
    auto* viewLayout = new QHBoxLayout(viewGroup);
    m_showOriginalButton = new QPushButton(QStringLiteral("Original"), viewGroup);
    m_showResultButton = new QPushButton(QStringLiteral("Result"), viewGroup);
    m_showResultButton->setEnabled(false);
    viewLayout->addWidget(m_showOriginalButton);
    viewLayout->addWidget(m_showResultButton);
    panelLayout->addWidget(viewGroup);

    auto* statsGroup = new QGroupBox(QStringLiteral("Quality"), panel);
    auto* statsLayout = new QVBoxLayout(statsGroup);
    m_qualityLabel = new QLabel(QStringLiteral("—"), statsGroup);
    m_qualityLabel->setObjectName(QStringLiteral("quality"));
    m_qualityLabel->setWordWrap(true);
    m_engineLabel = new QLabel(QString(), statsGroup);
    m_engineLabel->setWordWrap(true);
    statsLayout->addWidget(m_qualityLabel);
    statsLayout->addWidget(m_engineLabel);
    panelLayout->addWidget(statsGroup);

    m_log = new QPlainTextEdit(panel);
    m_log->setReadOnly(true);
    m_log->setPlaceholderText(QStringLiteral("Diagnostics and pipeline report appear here."));
    m_log->setMaximumBlockCount(4000);
    panelLayout->addWidget(m_log, 1);

    auto* footer = new QHBoxLayout();
    m_versionLabel = new QLabel(
        QStringLiteral("v%1").arg(UpdateChecker::currentVersion()), panel);
    m_versionLabel->setObjectName(QStringLiteral("version"));
    m_versionLabel->setToolTip(QStringLiteral(
        "Current build. Updates are checked against a release manifest."));
    m_updateButton = new QPushButton(QStringLiteral("Check for updates"), panel);
    m_updateButton->setToolTip(QStringLiteral(
        "Check the configured release feed, then download and install a newer "
        "version if one is available."));
    footer->addWidget(m_versionLabel);
    footer->addStretch(1);
    footer->addWidget(m_updateButton);
    panelLayout->addLayout(footer);

    panel->setMinimumWidth(300);
    panel->setMaximumWidth(380);

    // ---------------------------------------------------------------- viewport
    m_view = new MeshView(splitter);
    splitter->addWidget(panel);
    splitter->addWidget(m_view);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({ 340, 940 });

    setCentralWidget(splitter);
    statusBar()->showMessage(QStringLiteral("Ready"));

    setStyleSheet(QStringLiteral(R"(
        QMainWindow, QWidget { background: #1b1d26; color: #d8dce6; }
        QGroupBox { border: 1px solid #303546; border-radius: 6px; margin-top: 12px; }
        QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 4px; color: #9aa3b8; }
        QPushButton { background: #2a2f3f; border: 1px solid #3a425b; padding: 6px 10px; border-radius: 5px; }
        QPushButton:hover { background: #333a4d; }
        QPushButton:disabled { color: #6b7183; background: #232734; }
        QPushButton#remeshButton { background: #2f7ef7; border: none; font-weight: 600; }
        QPushButton#remeshButton:hover { background: #3d8bff; }
        QPushButton#remeshButton:disabled { background: #2a3550; color: #8a93a8; }
        QSpinBox, QDoubleSpinBox, QComboBox, QPlainTextEdit {
            background: #222634; border: 1px solid #333a4d; border-radius: 4px; padding: 3px;
        }
        QLabel#quality { font-size: 13px; font-weight: 600; }
        QLabel#version { color: #8a93a8; }
        QProgressBar { background: #222634; border: none; border-radius: 3px; }
        QProgressBar::chunk { background: #2f7ef7; border-radius: 3px; }
    )"));

    setAcceptDrops(true);

    connect(m_openButton, &QPushButton::clicked, this, &MainWindow::openFile);
    connect(m_saveButton, &QPushButton::clicked, this, &MainWindow::saveFile);
    connect(m_reportButton, &QPushButton::clicked, this, &MainWindow::saveReport);
    connect(m_remeshButton, &QPushButton::clicked, this, &MainWindow::startRemesh);
    connect(m_showOriginalButton, &QPushButton::clicked, this,
        [this]() { showResultView(false); });
    connect(m_showResultButton, &QPushButton::clicked, this,
        [this]() { showResultView(true); });
    connect(m_updateButton, &QPushButton::clicked, this,
        &MainWindow::checkForUpdates);
    connect(browseEngine, &QPushButton::clicked, this, &MainWindow::browseEnginePath);
}

void MainWindow::setTargetQuads(int quads)
{
    m_targetQuads->setValue(quads);
}

retopo::RemeshParams MainWindow::currentParams() const
{
    retopo::RemeshParams p;
    p.targetQuads = m_targetQuads->value();
    p.modelType = m_modelType->currentIndex() == 1
        ? retopo::ModelType::HardSurface
        : retopo::ModelType::Organic;
    p.adaptivity = m_adaptivity->value();
    p.anisotropy = m_anisotropy->value();
    p.sharpEdgeDegrees = m_sharpEdge->value();
    p.quiet = true;
    return p;
}

bool MainWindow::loadMesh(const QString& path, bool showErrors)
{
    retopo::Mesh mesh;
    std::string error;
    if (!retopo::loadObj(path.toStdString(), mesh, &error)) {
        if (showErrors) {
            QMessageBox::critical(this, QStringLiteral("Open failed"),
                QString::fromStdString(error));
        } else {
            log(QStringLiteral("Open failed: %1").arg(QString::fromStdString(error)));
        }
        return false;
    }

    m_inputMesh = std::move(mesh);
    m_inputPath = path;
    m_hasInput = true;
    m_resultMesh = retopo::Mesh {};
    m_hasResult = false;
    m_lastOutcome = RemeshOutcome {};
    m_view->clearResult();
    m_view->setSource(m_inputMesh);
    m_saveButton->setEnabled(false);
    m_reportButton->setEnabled(false);
    m_remeshButton->setEnabled(true);
    m_showResultButton->setEnabled(false);
    m_qualityLabel->setText(QStringLiteral("—"));
    m_engineLabel->clear();
    updateInputLabels();
    statusBar()->showMessage(QStringLiteral("Loaded %1")
            .arg(QFileInfo(path).fileName()));

    log(QStringLiteral("Loaded %1").arg(path));
    log(QStringLiteral("  %1 vertices, %2 faces, %3 triangles")
            .arg(m_inputMesh.vertices.size())
            .arg(m_inputMesh.faceCount())
            .arg(m_inputMesh.triangleCount()));
    return true;
}

void MainWindow::openFile()
{
    const QString path = QFileDialog::getOpenFileName(this,
        QStringLiteral("Open mesh"), QString(),
        QStringLiteral("Wavefront OBJ (*.obj);;All files (*)"));
    if (!path.isEmpty())
        loadMesh(path);
}

void MainWindow::browseEnginePath()
{
    const QString path = QFileDialog::getOpenFileName(this,
        QStringLiteral("Select remeshing engine executable"), QString(),
        QStringLiteral("Executables (*.exe);;All files (*)"));
    if (!path.isEmpty())
        m_enginePath->setText(path);
}

void MainWindow::saveFile()
{
    if (!m_hasResult)
        return;

    QString suggested = m_inputPath;
    if (!suggested.isEmpty()) {
        const QFileInfo info(suggested);
        suggested = info.absolutePath() + QLatin1Char('/')
            + info.completeBaseName() + QStringLiteral("_retopo.obj");
    }

    const QString path = QFileDialog::getSaveFileName(this,
        QStringLiteral("Save retopologized mesh"), suggested,
        QStringLiteral("Wavefront OBJ (*.obj)"));
    if (path.isEmpty())
        return;

    std::string error;
    if (!retopo::saveObj(path.toStdString(), m_resultMesh, &error)) {
        if (m_interactive) {
            QMessageBox::critical(this, QStringLiteral("Save failed"),
                QString::fromStdString(error));
        } else {
            log(QStringLiteral("Save failed: %1").arg(QString::fromStdString(error)));
        }
        return;
    }
    statusBar()->showMessage(QStringLiteral("Saved %1").arg(QFileInfo(path).fileName()));
    log(QStringLiteral("Saved %1").arg(path));
}

void MainWindow::startRemesh()
{
    if (!m_hasInput || m_running)
        return;

    setBusy(true);
    log(QStringLiteral("Remeshing… target %1 quads")
            .arg(m_targetQuads->value()));

    const retopo::Mesh input = m_inputMesh;
    const retopo::RemeshParams params = currentParams();
    const bool repair = m_repairCheck->isChecked();
    const QString engineMode = m_engine->currentData().toString();
    const QString enginePath = m_enginePath->text().trimmed();

    if (!m_watcher) {
        m_watcher = new QFutureWatcher<RemeshOutcome>(this);
        connect(m_watcher, &QFutureWatcher<RemeshOutcome>::finished, this, [this]() {
            const RemeshOutcome outcome = m_watcher->result();
            setBusy(false);
            handleOutcome(outcome);
        });
    }

    m_watcher->setFuture(QtConcurrent::run([input, params, repair, engineMode, enginePath]() {
        return runJob(input, params, repair, engineMode, enginePath);
    }));
}

void MainWindow::runRemeshBlocking()
{
    if (!m_hasInput)
        return;
    const RemeshOutcome outcome = runJob(
        m_inputMesh, currentParams(), m_repairCheck->isChecked(),
        m_engine->currentData().toString(), m_enginePath->text().trimmed());
    handleOutcome(outcome);
}

void MainWindow::handleOutcome(const RemeshOutcome& outcome)
{
    if (!outcome.ok) {
        if (m_interactive) {
            QMessageBox::warning(this, QStringLiteral("Remesh failed"),
                QStringLiteral("The engine could not produce a mesh. See the log for details."));
        }
        log(QStringLiteral("Remesh failed."));
        if (!outcome.diagnostics.isEmpty())
            log(outcome.diagnostics);
        return;
    }

    m_resultMesh = outcome.mesh;
    m_hasResult = true;
    m_lastOutcome = outcome;
    m_view->setResult(m_resultMesh);
    m_saveButton->setEnabled(true);
    m_reportButton->setEnabled(true);
    m_showResultButton->setEnabled(true);
    updateQualityLabels(outcome);

    log(QStringLiteral("Done in %1 s (%2 attempt(s), score %3, engine %4)")
            .arg(outcome.seconds, 0, 'f', 2)
            .arg(outcome.attempts)
            .arg(outcome.score, 0, 'f', 1)
            .arg(outcome.engineName.isEmpty() ? QStringLiteral("unknown") : outcome.engineName));
    if (outcome.repaired && !outcome.repairSummary.isEmpty())
        log(outcome.repairSummary);
    if (!outcome.summary.isEmpty())
        log(outcome.summary);
    log(QStringLiteral("  %1 vertices, %2 faces, %3 quads (%4% pure)")
            .arg(m_resultMesh.vertices.size())
            .arg(m_resultMesh.faceCount())
            .arg(m_resultMesh.quadCount())
            .arg(outcome.stats.quadRatio * 100.0, 0, 'f', 1));

    statusBar()->showMessage(QStringLiteral("Remesh complete"));
}

void MainWindow::updateInputLabels()
{
    m_inputLabel->setText(QStringLiteral("%1\n%2 tris · %3 verts")
            .arg(QFileInfo(m_inputPath).fileName())
            .arg(m_inputMesh.triangleCount())
            .arg(m_inputMesh.vertices.size()));
}

void MainWindow::updateQualityLabels(const RemeshOutcome& outcome)
{
    const auto& s = outcome.stats;
    m_qualityLabel->setText(QStringLiteral("%1% quads · %2")
            .arg(s.quadRatio * 100.0, 0, 'f', 1)
            .arg(s.structurallySound
                    ? (s.closed ? QStringLiteral("closed, valid")
                                : QStringLiteral("open, valid"))
                    : QStringLiteral("has defects")));
    m_engineLabel->setText(QStringLiteral("%1 · %2 quads · %3 attempts · score %4 · %5 s")
            .arg(outcome.engineName.isEmpty() ? QStringLiteral("engine") : outcome.engineName)
            .arg(m_resultMesh.quadCount())
            .arg(outcome.attempts)
            .arg(outcome.score, 0, 'f', 1)
            .arg(outcome.seconds, 0, 'f', 2));
}

void MainWindow::setBusy(bool busy)
{
    m_running = busy;
    m_openButton->setEnabled(!busy);
    m_remeshButton->setEnabled(!busy && m_hasInput);
    m_remeshButton->setText(busy ? QStringLiteral("Remeshing…")
                                 : QStringLiteral("Remesh It"));
    m_targetQuads->setEnabled(!busy);
    m_modelType->setEnabled(!busy);
    m_engine->setEnabled(!busy);
    m_enginePath->setEnabled(!busy);
    m_adaptivity->setEnabled(!busy);
    m_anisotropy->setEnabled(!busy);
    m_sharpEdge->setEnabled(!busy);
    m_repairCheck->setEnabled(!busy);
    m_updateButton->setEnabled(!busy && !m_updateChecking);
    m_saveButton->setEnabled(!busy && m_hasResult);
    m_reportButton->setEnabled(!busy && m_hasResult);
    m_progress->setVisible(busy);
    if (busy) {
        statusBar()->showMessage(QStringLiteral("Remeshing…"));
        QApplication::setOverrideCursor(Qt::WaitCursor);
    } else {
        QApplication::restoreOverrideCursor();
    }
}

void MainWindow::checkForUpdates()
{
    if (m_running || m_updateChecking)
        return;

    if (!m_updates) {
        m_updates = new UpdateChecker(this);

        connect(m_updates, &UpdateChecker::checkFinished, this,
            &MainWindow::handleUpdateCheck);

        connect(m_updates, &UpdateChecker::downloadProgress, this,
            [this](qint64 received, qint64 total) {
                if (!m_updateProgress)
                    return;
                if (total > 0) {
                    m_updateProgress->setRange(0, 100);
                    m_updateProgress->setValue(
                        static_cast<int>(received * 100 / total));
                } else {
                    m_updateProgress->setRange(0, 0);
                }
            });

        connect(m_updates, &UpdateChecker::downloadFinished, this,
            [this](const QString& path, const UpdateInfo& info) {
                if (m_updateProgress) {
                    m_updateProgress->close();
                    m_updateProgress->deleteLater();
                    m_updateProgress = nullptr;
                }

                QString error;
                const QString appExe = QCoreApplication::applicationFilePath();
                if (!UpdateChecker::launchUpdater(path,
                        QCoreApplication::applicationDirPath(), appExe,
                        QCoreApplication::applicationPid(), info.sha256, &error)) {
                    log(QStringLiteral("Update failed: %1").arg(error));
                    if (m_interactive) {
                        QMessageBox::critical(this,
                            QStringLiteral("Update failed"), error);
                    }
                    return;
                }

                log(QStringLiteral("Update downloaded; restarting to install %1")
                        .arg(info.version));
                statusBar()->showMessage(
                    QStringLiteral("Restarting to install update…"));
                if (m_interactive) {
                    QMessageBox::information(this,
                        QStringLiteral("Installing update"),
                        QStringLiteral("Retopologizer will close and restart to "
                                       "install version %1.")
                            .arg(info.version));
                }
                QTimer::singleShot(0, qApp, &QCoreApplication::quit);
            });

        connect(m_updates, &UpdateChecker::downloadFailed, this,
            [this](const QString& message) {
                if (m_updateProgress) {
                    m_updateProgress->close();
                    m_updateProgress->deleteLater();
                    m_updateProgress = nullptr;
                }
                log(QStringLiteral("Update failed: %1").arg(message));
                statusBar()->showMessage(QStringLiteral("Update failed"));
                if (m_interactive) {
                    QMessageBox::critical(this,
                        QStringLiteral("Update failed"), message);
                }
            });
    }

    m_updateChecking = true;
    m_updateButton->setEnabled(false);
    m_updateButton->setText(QStringLiteral("Checking…"));
    statusBar()->showMessage(QStringLiteral("Checking for updates…"));
    log(QStringLiteral("Checking for updates (current version %1)…")
            .arg(UpdateChecker::currentVersion()));
    m_updates->check();
}

void MainWindow::handleUpdateCheck(const UpdateInfo& info)
{
    m_updateChecking = false;
    m_updateButton->setEnabled(!m_running);
    m_updateButton->setText(QStringLiteral("Check for updates"));

    if (!info.error.isEmpty()) {
        log(QStringLiteral("Update check failed: %1").arg(info.error));
        statusBar()->showMessage(QStringLiteral("Update check failed"));
        if (m_interactive) {
            QMessageBox::information(this, QStringLiteral("Updates"),
                QStringLiteral("%1\n\nCurrent version: %2")
                    .arg(info.error, UpdateChecker::currentVersion()));
        }
        return;
    }

    if (!info.available) {
        log(QStringLiteral("Update check: %1 is up to date (feed version %2)")
                .arg(UpdateChecker::currentVersion(), info.version));
        statusBar()->showMessage(QStringLiteral("Retopologizer is up to date"));
        if (m_interactive) {
            QMessageBox::information(this, QStringLiteral("Updates"),
                QStringLiteral("Retopologizer %1 is up to date.")
                    .arg(UpdateChecker::currentVersion()));
        }
        return;
    }

    log(QStringLiteral("Update available: %1 (current %2). Downloading and installing...")
            .arg(info.version, UpdateChecker::currentVersion()));
    statusBar()->showMessage(
        QStringLiteral("Update available: %1 - downloading...").arg(info.version));
    if (!m_interactive)
        return;

    // User explicitly clicked "Check for updates"; automatically pull and apply.
    downloadUpdate(info);
}

void MainWindow::downloadUpdate(const UpdateInfo& info)
{
    if (!m_updates)
        return;

    if (!m_updateProgress) {
        m_updateProgress = new QProgressDialog(this);
        m_updateProgress->setWindowTitle(QStringLiteral("Updating Retopologizer"));
        m_updateProgress->setWindowModality(Qt::WindowModal);
        m_updateProgress->setCancelButtonText(QStringLiteral("Cancel"));
        m_updateProgress->setMinimumDuration(0);
        m_updateProgress->setAutoClose(false);
        m_updateProgress->setAutoReset(false);
        connect(m_updateProgress, &QProgressDialog::canceled, this, [this]() {
            if (m_updates)
                m_updates->abortDownload();
            if (m_updateProgress) {
                m_updateProgress->close();
                m_updateProgress->deleteLater();
                m_updateProgress = nullptr;
            }
            log(QStringLiteral("Update download canceled."));
            statusBar()->showMessage(QStringLiteral("Update canceled"));
        });
    }

    m_updateProgress->setLabelText(
        QStringLiteral("Downloading Retopologizer %1…").arg(info.version));
    m_updateProgress->setRange(0, 0);
    m_updateProgress->show();
    m_updates->download(info);
}

void MainWindow::saveReport()
{
    if (!m_hasResult)
        return;

    QString suggested = m_inputPath;
    if (!suggested.isEmpty()) {
        const QFileInfo info(suggested);
        suggested = info.absolutePath() + QLatin1Char('/')
            + info.completeBaseName() + QStringLiteral("_retopo.txt");
    }
    const QString path = QFileDialog::getSaveFileName(this,
        QStringLiteral("Save report"), suggested,
        QStringLiteral("Text report (*.txt)"));
    if (path.isEmpty())
        return;
    writeReport(path);
}

bool MainWindow::writeReport(const QString& path)
{
    if (!m_hasResult)
        return false;

    std::ofstream out(path.toStdString());
    if (!out) {
        if (m_interactive) {
            QMessageBox::critical(this, QStringLiteral("Save failed"),
                QStringLiteral("Could not write %1").arg(path));
        } else {
            log(QStringLiteral("Report save failed: %1").arg(path));
        }
        return false;
    }

    const RemeshOutcome& o = m_lastOutcome;
    auto yesNo = [](bool v) { return v ? "yes" : "no"; };

    out << "Retopologizer report\n"
        << "====================\n\n"
        << "input: " << m_inputPath.toStdString() << "\n"
        << "target_quads: " << o.targetQuads << "\n"
        << "engine: " << o.engineName.toStdString() << "\n"
        << "repaired_input: " << yesNo(o.repaired) << "\n";
    if (o.repaired && !o.repairSummary.isEmpty())
        out << "repair_summary: " << o.repairSummary.toStdString() << "\n";
    out << "\ninput_vertices: " << m_inputMesh.vertices.size() << "\n"
        << "input_faces: " << m_inputMesh.faceCount() << "\n"
        << "input_triangles: " << m_inputMesh.triangleCount() << "\n"
        << "output_vertices: " << m_resultMesh.vertices.size() << "\n"
        << "output_faces: " << m_resultMesh.faceCount() << "\n"
        << "output_quads: " << m_resultMesh.quadCount() << "\n"
        << "output_non_quads: " << m_resultMesh.nonQuadCount() << "\n"
        << "output_quad_ratio: " << o.stats.quadRatio << "\n"
        << "output_closed: " << yesNo(o.stats.closed) << "\n"
        << "output_manifold: " << yesNo(o.stats.manifold) << "\n"
        << "output_valid: " << yesNo(o.stats.structurallySound) << "\n"
        << "output_oriented: " << yesNo(o.stats.consistentlyOriented) << "\n"
        << "boundary_edges: " << o.stats.boundaryEdges << "\n"
        << "boundary_loops: " << o.stats.boundaryLoops << "\n"
        << "non_manifold_edges: " << o.stats.nonManifoldEdges << "\n"
        << "orientation_conflicts: " << o.stats.orientationConflicts << "\n"
        << "edge_length_cov: " << o.stats.edgeLengthCov << "\n"
        << "degenerate_faces: " << o.stats.degenerateFaces << "\n"
        << "duplicate_faces: " << o.stats.duplicateFaces << "\n"
        << "isolated_vertices: " << o.stats.isolatedVertices << "\n"
        << "attempts: " << o.attempts << "\n"
        << "score: " << o.score << "\n"
        << "engine_seconds: " << o.seconds << "\n";

    statusBar()->showMessage(QStringLiteral("Report saved %1")
            .arg(QFileInfo(path).fileName()));
    log(QStringLiteral("Report saved %1").arg(path));
    return true;
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event)
{
    if (m_running || !event->mimeData()->hasUrls())
        return;
    for (const QUrl& url : event->mimeData()->urls()) {
        if (url.isLocalFile()
            && url.toLocalFile().endsWith(QStringLiteral(".obj"),
                Qt::CaseInsensitive)) {
            event->acceptProposedAction();
            return;
        }
    }
}

void MainWindow::dropEvent(QDropEvent* event)
{
    for (const QUrl& url : event->mimeData()->urls()) {
        if (!url.isLocalFile())
            continue;
        const QString path = url.toLocalFile();
        if (path.endsWith(QStringLiteral(".obj"), Qt::CaseInsensitive)) {
            event->acceptProposedAction();
            loadMesh(path);
            return;
        }
    }
}

void MainWindow::showResultView(bool showResult)
{
    if (showResult && !m_hasResult)
        return;
    m_view->setShowResult(showResult);
}

void MainWindow::log(const QString& text)
{
    m_log->appendPlainText(text);
}
