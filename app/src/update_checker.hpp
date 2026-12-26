#pragma once

#include <QObject>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;

// Result of reading an update manifest.
struct UpdateInfo {
    bool available = false;   // a newer version than this build
    QString version;          // version advertised by the manifest
    QString notes;            // release notes (may be empty)
    QString downloadUrl;      // absolute URL/path of the release archive
    QString sha256;           // lowercase hex digest of the archive
    qint64 size = 0;          // expected archive size in bytes (0 = unknown)
    QString error;            // non-empty when the check failed
};

// Checks a release manifest and downloads release archives.
//
// The feed is configured (in order) by:
//   1. the RETOPOLOGIZER_UPDATE_URL environment variable,
//   2. `manifest` in %LOCALAPPDATA%\Retopologizer\update-config.json,
//   3. `manifest` in <app dir>\update-config.json.
//
// The value may be an https:// URL, a file:// URL or a plain filesystem path.
// Manifests are JSON:
//   { "version": "0.2.0", "url": "https://…/Retopologizer-0.2.0-win64.zip",
//     "sha256": "…", "size": 123456, "notes": "…" }
// GitHub's `/releases/latest` JSON (tag_name + assets[].browser_download_url) is
// also accepted. A SHA-256 checksum is required for remote downloads.
class UpdateChecker : public QObject {
    Q_OBJECT

public:
    explicit UpdateChecker(QObject* parent = nullptr);

    static QString currentVersion();
    static QString configPath();
    static QString dataRoot();
    static QString manifestLocation();
    static QString updaterScriptPath();

    // Starts an asynchronous check. Emits checkFinished exactly once.
    void check();

    // Downloads `info.downloadUrl` into the per-user updates folder. Emits
    // downloadProgress/downloadFinished, or downloadFailed on error.
    void download(const UpdateInfo& info);
    void abortDownload();

    // Launches scripts/update.ps1 detached: it waits for this process to exit,
    // replaces the app in `installDir`, and restarts it.
    static bool launchUpdater(const QString& archivePath, const QString& installDir,
        const QString& appExe, qint64 waitPid, const QString& sha256,
        QString* error);

signals:
    void checkFinished(const UpdateInfo& info);
    void downloadProgress(qint64 received, qint64 total);
    void downloadFinished(const QString& path, const UpdateInfo& info);
    void downloadFailed(const QString& message);

private:
    void handleManifest(const QByteArray& data, const QUrl& baseUrl);

    QNetworkAccessManager* m_net = nullptr;
    QNetworkReply* m_reply = nullptr;
    bool m_downloading = false;
    UpdateInfo m_downloadInfo;
    QString m_downloadPath;
};
