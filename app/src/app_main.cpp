#include "main_window.hpp"
#include "update_checker.hpp"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPixmap>
#include <QTimer>

#include <cstring>

namespace {

// Offscreen screenshot mode. Loads an optional mesh, optionally remeshes,
// renders one frame and writes a PNG. Runs headless via the offscreen QPA
// platform so it works over SSH/CI without a desktop session.
int runScreenshot(QApplication& app, const QString& meshPath,
    const QString& outputPng, const QString& reportPath, int targetQuads,
    bool remesh)
{
    MainWindow window;
    window.resize(1280, 820);
    window.setInteractive(false);
    window.show();

    if (!meshPath.isEmpty()) {
        if (!window.loadMesh(meshPath, false)) {
            qCritical("Failed to load mesh: %s", qPrintable(meshPath));
            return 1;
        }
        if (targetQuads > 0)
            window.setTargetQuads(targetQuads);
        if (remesh)
            window.runRemeshBlocking();
        if (remesh && !reportPath.isEmpty()) {
            if (!window.writeReport(reportPath)) {
                qCritical("Failed to write report: %s", qPrintable(reportPath));
                return 1;
            }
            qInfo("Wrote %s", qPrintable(reportPath));
        }
    }

    // Let the widget graph settle (layout, deferred paint) before grabbing.
    app.processEvents();
    QPixmap shot = window.grab();
    if (shot.isNull()) {
        qCritical("Failed to capture window");
        return 1;
    }
    if (!shot.save(outputPng, "PNG")) {
        qCritical("Failed to write %s", qPrintable(outputPng));
        return 1;
    }
    qInfo("Wrote %s (%dx%d)", qPrintable(outputPng),
        shot.width(), shot.height());
    return 0;
}

// Headless update check used by scripts/tests. Writes a small JSON status file
// so the result is available even though the GUI subsystem has no console.
int runUpdateCheck(const QString& outputPath, int timeoutMs)
{
    UpdateChecker checker;
    QEventLoop loop;
    UpdateInfo result;
    bool completed = false;

    QObject::connect(&checker, &UpdateChecker::checkFinished, &loop,
        [&](const UpdateInfo& info) {
            result = info;
            completed = true;
            loop.quit();
        });

    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, [&]() {
        loop.quit();
    });
    timer.start(timeoutMs);

    checker.check();
    if (!completed)
        loop.exec();

    QJsonObject out;
    out.insert(QStringLiteral("current_version"), UpdateChecker::currentVersion());
    out.insert(QStringLiteral("manifest"), UpdateChecker::manifestLocation());
    if (!completed) {
        out.insert(QStringLiteral("status"), QStringLiteral("timeout"));
        out.insert(QStringLiteral("error"),
            QStringLiteral("Update check timed out after %1 ms.").arg(timeoutMs));
    } else if (!result.error.isEmpty()) {
        out.insert(QStringLiteral("status"), QStringLiteral("error"));
        out.insert(QStringLiteral("error"), result.error);
    } else {
        out.insert(QStringLiteral("status"),
            result.available ? QStringLiteral("update_available")
                             : QStringLiteral("up_to_date"));
        out.insert(QStringLiteral("version"), result.version);
        out.insert(QStringLiteral("notes"), result.notes);
        out.insert(QStringLiteral("download_url"), result.downloadUrl);
        out.insert(QStringLiteral("sha256"), result.sha256);
        out.insert(QStringLiteral("size"), static_cast<double>(result.size));
    }

    const QByteArray payload = QJsonDocument(out).toJson(QJsonDocument::Indented);
    const QFileInfo info(outputPath);
    if (!info.absoluteDir().exists())
        QDir().mkpath(info.absolutePath());
    QFile file(outputPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        qCritical("Failed to write update status: %s", qPrintable(outputPath));
        return 1;
    }
    file.write(payload);
    file.close();

    qInfo("Update check: %s", qPrintable(out.value(QStringLiteral("status")).toString()));
    return 0;
}

} // namespace

int main(int argc, char** argv)
{
    // The QPA platform must be chosen before QApplication is constructed.
    // Screenshot and update-check modes run headless, so force the offscreen
    // plugin up front.
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--screenshot") == 0
            || std::strcmp(argv[i], "--check-updates") == 0) {
            qputenv("QT_QPA_PLATFORM", "offscreen");
            break;
        }
    }

    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Retopologizer"));
    QApplication::setApplicationVersion(QStringLiteral(RETOPOLOGIZER_VERSION));
    QApplication::setOrganizationName(QStringLiteral("Retopologizer"));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("Local automatic quad retopology."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("mesh"),
        QStringLiteral("Optional OBJ mesh to open on startup."));

    QCommandLineOption screenshotOption(QStringLiteral("screenshot"),
        QStringLiteral("Capture a PNG of the window and exit (headless)."),
        QStringLiteral("png"));
    QCommandLineOption targetOption(QStringLiteral("target-quads"),
        QStringLiteral("Target quad count for the screenshot remesh."),
        QStringLiteral("n"), QStringLiteral("10000"));
    QCommandLineOption remeshOption(QStringLiteral("remesh"),
        QStringLiteral("Run the remesher before capturing the screenshot."));
    QCommandLineOption saveReportOption(QStringLiteral("save-report"),
        QStringLiteral("Write a text quality report to this path (with --remesh)."),
        QStringLiteral("txt"));
    QCommandLineOption checkUpdatesOption(QStringLiteral("check-updates"),
        QStringLiteral("Check the update feed, write JSON status to this path and exit."),
        QStringLiteral("json"));
    QCommandLineOption updateUrlOption(QStringLiteral("update-url"),
        QStringLiteral("Override the update manifest URL/path for this run."),
        QStringLiteral("url"));

    parser.addOption(screenshotOption);
    parser.addOption(targetOption);
    parser.addOption(remeshOption);
    parser.addOption(saveReportOption);
    parser.addOption(checkUpdatesOption);
    parser.addOption(updateUrlOption);
    parser.process(app);

    if (parser.isSet(updateUrlOption))
        qputenv("RETOPOLOGIZER_UPDATE_URL",
            parser.value(updateUrlOption).toUtf8());

    const QStringList positional = parser.positionalArguments();
    const QString meshPath = positional.isEmpty() ? QString() : positional.first();

    if (parser.isSet(checkUpdatesOption)) {
        return runUpdateCheck(parser.value(checkUpdatesOption), 60000);
    }

    if (parser.isSet(screenshotOption)) {
        bool ok = false;
        const int target = parser.value(targetOption).toInt(&ok);
        return runScreenshot(app, meshPath, parser.value(screenshotOption),
            parser.value(saveReportOption), ok ? target : 10000,
            parser.isSet(remeshOption));
    }

    MainWindow window;
    window.show();
    if (!meshPath.isEmpty())
        window.loadMesh(meshPath);
    return app.exec();
}
