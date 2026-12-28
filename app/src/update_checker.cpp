#include "update_checker.hpp"

#include "retopologizer/update/version.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>

namespace {

QString localDataRoot()
{
    const QString local = qEnvironmentVariable("LOCALAPPDATA");
    if (!local.isEmpty())
        return QDir::fromNativeSeparators(local) + QStringLiteral("/Retopologizer");
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
        + QStringLiteral("/Retopologizer");
}

QString value(const QJsonObject& obj, const char* key)
{
    const QJsonValue v = obj.value(QLatin1String(key));
    if (v.isString())
        return v.toString().trimmed();
    if (v.isDouble())
        return QString::number(static_cast<qint64>(v.toDouble()));
    return QString();
}

bool looksLikeUrl(const QString& text)
{
    return text.contains(QStringLiteral("://"), Qt::CaseInsensitive);
}

QUrl resolveLocation(const QString& text, const QUrl& base = QUrl())
{
    if (looksLikeUrl(text))
        return QUrl(text);
    if (QFileInfo(text).isAbsolute())
        return QUrl::fromLocalFile(QDir::fromNativeSeparators(text));
    if (base.isValid()) {
        if (!base.isLocalFile())
            return base.resolved(QUrl(text));
        const QString basePath = base.toLocalFile();
        const QString dir = QFileInfo(basePath).absolutePath();
        return QUrl::fromLocalFile(QDir(dir).filePath(QDir::fromNativeSeparators(text)));
    }
    return QUrl::fromLocalFile(QDir::fromNativeSeparators(text));
}

QString fileSha256(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file))
        return QString();
    return QString::fromLatin1(hash.result().toHex());
}

QString sanitize(const QString& value)
{
    QString out = value;
    out.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9._-]")),
        QStringLiteral("_"));
    return out.isEmpty() ? QStringLiteral("update") : out;
}

UpdateInfo failure(const QString& message)
{
    UpdateInfo info;
    info.error = message;
    return info;
}

QString networkError(const QNetworkReply* reply)
{
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 404)
        return QStringLiteral("HTTP 404 (Not Found)");
    if (status >= 400)
        return QStringLiteral("HTTP %1").arg(status);
    return reply->errorString();
}

bool isGitHubLatestReleaseFeed(const QUrl& url)
{
    return url.host().compare(QStringLiteral("api.github.com"), Qt::CaseInsensitive) == 0
        && url.path().contains(QStringLiteral("/releases/latest"), Qt::CaseInsensitive);
}

} // namespace

UpdateChecker::UpdateChecker(QObject* parent)
    : QObject(parent)
    , m_net(new QNetworkAccessManager(this))
{
}

QString UpdateChecker::currentVersion()
{
#ifdef RETOPOLOGIZER_VERSION
    return QStringLiteral(RETOPOLOGIZER_VERSION);
#else
    return QStringLiteral("0.0.0");
#endif
}

QString UpdateChecker::dataRoot()
{
    return localDataRoot();
}

QString UpdateChecker::configPath()
{
    return dataRoot() + QStringLiteral("/update-config.json");
}

QString UpdateChecker::manifestLocation()
{
    const QString env = qEnvironmentVariable("RETOPOLOGIZER_UPDATE_URL").trimmed();
    if (!env.isEmpty())
        return env;

    QStringList configs = { configPath(),
        QCoreApplication::applicationDirPath()
            + QStringLiteral("/update-config.json") };
    for (const QString& path : configs) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
        if (!doc.isObject())
            continue;
        for (const char* key : { "manifest", "url", "update" }) {
            const QString value = doc.object().value(QLatin1String(key)).toString().trimmed();
            if (!value.isEmpty())
                return value;
        }
    }

    // Default to the project's GitHub releases feed so "Check for updates"
    // works out of the box. Can be overridden via env/config above.
    return QStringLiteral(
        "https://api.github.com/repos/ParkerCannon/Retopologizer/releases/latest");
}

QString UpdateChecker::updaterScriptPath()
{
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        appDir + QStringLiteral("/update.ps1"),
        appDir + QStringLiteral("/scripts/update.ps1"),
        appDir + QStringLiteral("/../scripts/update.ps1"),
        dataRoot() + QStringLiteral("/update.ps1"),
        QDir::currentPath() + QStringLiteral("/scripts/update.ps1"),
    };
    for (const QString& candidate : candidates) {
        if (QFileInfo::exists(candidate))
            return QFileInfo(candidate).absoluteFilePath();
    }
    return QString();
}

void UpdateChecker::check()
{
    if (m_downloading) {
        emit checkFinished(failure(QStringLiteral(
            "An update download is already in progress.")));
        return;
    }
    if (m_reply) {
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }

    const QString location = manifestLocation();
    if (location.isEmpty()) {
        emit checkFinished(failure(QStringLiteral(
            "No update feed is configured.\n\n"
            "Set the RETOPOLOGIZER_UPDATE_URL environment variable, or put "
            "{\"manifest\": \"https://…/update.json\"} in\n%1")
                .arg(QDir::toNativeSeparators(configPath()))));
        return;
    }

    const QUrl url = resolveLocation(location);
    if (url.isLocalFile()) {
        QFile file(url.toLocalFile());
        if (!file.open(QIODevice::ReadOnly)) {
            emit checkFinished(failure(QStringLiteral("Could not read update manifest %1")
                    .arg(QDir::toNativeSeparators(url.toLocalFile()))));
            return;
        }
        handleManifest(file.readAll(), url);
        return;
    }

    if (!url.isValid() || (url.scheme() != QStringLiteral("https")
            && url.scheme() != QStringLiteral("http"))) {
        emit checkFinished(failure(QStringLiteral("Unsupported update URL: %1").arg(location)));
        return;
    }

    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
        QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader,
        QStringLiteral("Retopologizer/%1").arg(currentVersion()));
    request.setRawHeader("Accept", "application/json");

    m_reply = m_net->get(request);
    connect(m_reply, &QNetworkReply::finished, this, [this]() {
        QNetworkReply* reply = m_reply;
        m_reply = nullptr;
        if (!reply)
            return;
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 404
                && isGitHubLatestReleaseFeed(reply->url())) {
                emit checkFinished(failure(QStringLiteral(
                    "No published releases on GitHub yet for ParkerCannon/Retopologizer.\n\n"
                    "Publish a release containing Retopologizer-<version>-win64.zip "
                    "and update.json at\nhttps://github.com/ParkerCannon/Retopologizer/releases")));
                return;
            }
            emit checkFinished(failure(QStringLiteral("Update check failed: %1")
                    .arg(networkError(reply))));
            return;
        }
        handleManifest(reply->readAll(), reply->url());
    });
}

void UpdateChecker::handleManifest(const QByteArray& data, const QUrl& baseUrl)
{
    QJsonParseError parseError {};
    const QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
    if (!doc.isObject()) {
        emit checkFinished(failure(QStringLiteral("Update manifest is not valid JSON: %1")
                .arg(parseError.errorString())));
        return;
    }
    const QJsonObject obj = doc.object();

    UpdateInfo info;
    info.version = value(obj, "version");
    if (info.version.isEmpty())
        info.version = value(obj, "tag_name");
    if (info.version.isEmpty()) {
        emit checkFinished(failure(QStringLiteral(
            "Update manifest has no \"version\" field.")));
        return;
    }

    info.notes = value(obj, "notes");
    if (info.notes.isEmpty())
        info.notes = value(obj, "body");

    // GitHub's release JSON has a top-level "url" pointing at the API release
    // object (not a downloadable archive). For those payloads, resolve the URL
    // from the assets list instead.
    const bool githubRelease = obj.value(QLatin1String("tag_name")).isString()
        && obj.value(QLatin1String("assets")).isArray();
    QString url;
    if (!githubRelease) {
        url = value(obj, "url");
        if (url.isEmpty())
            url = value(obj, "downloadUrl");
        if (url.isEmpty())
            url = value(obj, "download_url");
    }

    QString hash = value(obj, "sha256");
    if (hash.isEmpty())
        hash = value(obj, "checksum");
    if (hash.isEmpty())
        hash = value(obj, "digest");
    if (hash.startsWith(QStringLiteral("sha256:"), Qt::CaseInsensitive))
        hash = hash.mid(7);

    const QJsonValue sizeValue = obj.value(QStringLiteral("size"));
    if (sizeValue.isDouble())
        info.size = static_cast<qint64>(sizeValue.toDouble());
    else if (sizeValue.isString())
        info.size = sizeValue.toString().toLongLong();

    // GitHub release payloads list assets instead of a single URL. Prefer a
    // packaged update.json manifest (contains sha256), otherwise use the zip
    // asset and its digest/size from the GitHub API.
    if (url.isEmpty() && obj.value(QStringLiteral("assets")).isArray()) {
        const QJsonArray assets = obj.value(QStringLiteral("assets")).toArray();
        QJsonObject zipAsset;
        QJsonObject manifestAsset;
        for (const QJsonValue& entry : assets) {
            const QJsonObject asset = entry.toObject();
            const QString name = asset.value(QStringLiteral("name")).toString().trimmed();
            const QString lower = name.toLower();
            if (lower == QStringLiteral("update.json") || lower == QStringLiteral("manifest.json"))
                manifestAsset = asset;
            if (zipAsset.isEmpty() && lower.endsWith(QStringLiteral(".zip")))
                zipAsset = asset;
        }

        // If the release ships an update manifest asset, fetch it. It carries
        // the authoritative URL + sha256 produced by package-release.ps1.
        if (!manifestAsset.isEmpty()) {
            QString manifestUrl = manifestAsset.value(QStringLiteral("browser_download_url")).toString();
            if (manifestUrl.isEmpty())
                manifestUrl = manifestAsset.value(QStringLiteral("url")).toString();
            const QUrl manifestResolved = resolveLocation(manifestUrl, baseUrl);
            if (manifestResolved.isValid() && !manifestResolved.isLocalFile()
                && (manifestResolved.scheme() == QStringLiteral("https")
                    || manifestResolved.scheme() == QStringLiteral("http"))) {
                QNetworkRequest request(manifestResolved);
                request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                    QNetworkRequest::NoLessSafeRedirectPolicy);
                request.setHeader(QNetworkRequest::UserAgentHeader,
                    QStringLiteral("Retopologizer/%1").arg(currentVersion()));
                request.setRawHeader("Accept", "application/json, application/octet-stream");
                m_reply = m_net->get(request);
                connect(m_reply, &QNetworkReply::finished, this, [this]() {
                    QNetworkReply* reply = m_reply;
                    m_reply = nullptr;
                    if (!reply)
                        return;
                    reply->deleteLater();
                    if (reply->error() != QNetworkReply::NoError) {
                        emit checkFinished(failure(QStringLiteral("Update check failed: %1")
                                .arg(networkError(reply))));
                        return;
                    }
                    handleManifest(reply->readAll(), reply->url());
                });
                return;
            }
            // Fall through to local/other manifest URL handling below by treating
            // it as the manifest location.
            if (manifestResolved.isLocalFile()) {
                QFile file(manifestResolved.toLocalFile());
                if (file.open(QIODevice::ReadOnly)) {
                    handleManifest(file.readAll(), manifestResolved);
                    return;
                }
            }
        }

        if (!zipAsset.isEmpty()) {
            url = zipAsset.value(QStringLiteral("browser_download_url")).toString();
            if (url.isEmpty())
                url = zipAsset.value(QStringLiteral("url")).toString();
            if (hash.isEmpty()) {
                QString digest = zipAsset.value(QStringLiteral("digest")).toString().trimmed();
                if (digest.startsWith(QStringLiteral("sha256:"), Qt::CaseInsensitive))
                    digest = digest.mid(7);
                // GitHub may also expose checksums in other forms; only accept hex sha256.
                static const QRegularExpression hex256(QStringLiteral("^[0-9a-fA-F]{64}$"));
                if (hex256.match(digest).hasMatch())
                    hash = digest;
            }
            if (info.size <= 0) {
                const QJsonValue assetSize = zipAsset.value(QStringLiteral("size"));
                if (assetSize.isDouble())
                    info.size = static_cast<qint64>(assetSize.toDouble());
                else if (assetSize.isString())
                    info.size = assetSize.toString().toLongLong();
            }
        }
    }

    if (hash.startsWith(QStringLiteral("sha256:"), Qt::CaseInsensitive))
        hash = hash.mid(7);
    info.sha256 = hash.toLower();

    if (url.isEmpty()) {
        info.error = QStringLiteral(
            "Update manifest has no download URL (expected \"url\").");
        emit checkFinished(info);
        return;
    }

    const QUrl downloadUrl = resolveLocation(url, baseUrl);
    if (!downloadUrl.isValid()) {
        info.error = QStringLiteral("Update manifest download URL is invalid: %1").arg(url);
        emit checkFinished(info);
        return;
    }
    info.downloadUrl = downloadUrl.toString();

    // Remote updates must be verifiable end to end.
    if (!downloadUrl.isLocalFile() && info.sha256.isEmpty()) {
        info.error = QStringLiteral(
            "Update manifest is missing a sha256 checksum, so the download "
            "cannot be trusted. Refusing to install it.");
        emit checkFinished(info);
        return;
    }

    info.available = retopo::isNewerVersion(
        info.version.toStdString(), currentVersion().toStdString());
    emit checkFinished(info);
}

void UpdateChecker::download(const UpdateInfo& info)
{
    abortDownload();
    m_downloadInfo = info;

    if (info.downloadUrl.isEmpty()) {
        emit downloadFailed(QStringLiteral("No download URL."));
        return;
    }
    const QUrl url = resolveLocation(info.downloadUrl);
    if (!url.isValid()) {
        emit downloadFailed(QStringLiteral("Invalid download URL: %1").arg(info.downloadUrl));
        return;
    }
    if (!url.isLocalFile() && info.sha256.isEmpty()) {
        emit downloadFailed(QStringLiteral(
            "Refusing to download an update without a sha256 checksum."));
        return;
    }

    const QString dir = dataRoot() + QStringLiteral("/updates");
    if (!QDir().mkpath(dir)) {
        emit downloadFailed(QStringLiteral("Could not create %1").arg(QDir::toNativeSeparators(dir)));
        return;
    }
    m_downloadPath = dir + QStringLiteral("/Retopologizer-%1.zip")
                             .arg(sanitize(info.version));
    QFile::remove(m_downloadPath);

    // Local archives can be copied immediately.
    if (url.isLocalFile()) {
        if (!QFile::copy(url.toLocalFile(), m_downloadPath)) {
            emit downloadFailed(QStringLiteral("Could not copy %1")
                    .arg(QDir::toNativeSeparators(url.toLocalFile())));
            return;
        }
        const QString hash = fileSha256(m_downloadPath);
        if (!info.sha256.isEmpty() && hash != info.sha256) {
            QFile::remove(m_downloadPath);
            emit downloadFailed(QStringLiteral(
                "Downloaded file failed checksum verification (expected %1, got %2).")
                    .arg(info.sha256, hash));
            return;
        }
        emit downloadProgress(1, 1);
        emit downloadFinished(m_downloadPath, info);
        return;
    }

    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
        QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader,
        QStringLiteral("Retopologizer/%1").arg(currentVersion()));

    auto* save = new QSaveFile(m_downloadPath, this);
    if (!save->open(QIODevice::WriteOnly)) {
        save->deleteLater();
        emit downloadFailed(QStringLiteral("Could not write %1")
                .arg(QDir::toNativeSeparators(m_downloadPath)));
        return;
    }

    m_downloading = true;
    m_reply = m_net->get(request);
    QNetworkReply* reply = m_reply;

    connect(reply, &QNetworkReply::readyRead, this, [this, reply, save]() {
        if (m_reply != reply)
            return;
        save->write(reply->readAll());
    });
    connect(reply, &QNetworkReply::downloadProgress, this,
        [this, reply](qint64 received, qint64 total) {
            if (m_reply == reply)
                emit downloadProgress(received, total);
        });
    connect(reply, &QNetworkReply::finished, this, [this, reply, save]() {
        if (m_reply != reply) {
            save->cancelWriting();
            save->deleteLater();
            return;
        }
        m_reply = nullptr;
        m_downloading = false;
        reply->deleteLater();

        if (reply->error() != QNetworkReply::NoError) {
            save->cancelWriting();
            save->deleteLater();
            QFile::remove(m_downloadPath);
            emit downloadFailed(QStringLiteral("Download failed: %1")
                    .arg(reply->errorString()));
            return;
        }

        // Flush whatever remains in the socket buffer.
        save->write(reply->readAll());
        if (!save->commit()) {
            save->deleteLater();
            QFile::remove(m_downloadPath);
            emit downloadFailed(QStringLiteral("Could not finalize %1")
                    .arg(QDir::toNativeSeparators(m_downloadPath)));
            return;
        }
        save->deleteLater();

        const qint64 actualSize = QFileInfo(m_downloadPath).size();
        if (m_downloadInfo.size > 0 && actualSize != m_downloadInfo.size) {
            QFile::remove(m_downloadPath);
            emit downloadFailed(QStringLiteral(
                "Downloaded size mismatch (expected %1 bytes, got %2).")
                    .arg(m_downloadInfo.size)
                    .arg(actualSize));
            return;
        }
        if (!m_downloadInfo.sha256.isEmpty()) {
            const QString hash = fileSha256(m_downloadPath);
            if (hash != m_downloadInfo.sha256) {
                QFile::remove(m_downloadPath);
                emit downloadFailed(QStringLiteral(
                    "Downloaded file failed checksum verification (expected %1, got %2).")
                        .arg(m_downloadInfo.sha256, hash));
                return;
            }
        }
        emit downloadFinished(m_downloadPath, m_downloadInfo);
    });
}

void UpdateChecker::abortDownload()
{
    if (m_reply && m_downloading) {
        QNetworkReply* reply = m_reply;
        m_reply = nullptr;
        m_downloading = false;
        reply->abort();
        reply->deleteLater();
        QFile::remove(m_downloadPath);
    }
}

bool UpdateChecker::launchUpdater(const QString& archivePath, const QString& installDir,
    const QString& appExe, qint64 waitPid, const QString& sha256, QString* error)
{
    const QString script = updaterScriptPath();
    if (script.isEmpty()) {
        if (error) {
            *error = QStringLiteral(
                "update.ps1 was not found next to the application. Re-run the "
                "installer or extract the release archive manually.");
        }
        return false;
    }

    QStringList args = { QStringLiteral("-NoProfile"),
        QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"),
        QStringLiteral("-File"), QDir::toNativeSeparators(script),
        QStringLiteral("-Zip"), QDir::toNativeSeparators(archivePath),
        QStringLiteral("-InstallDir"), QDir::toNativeSeparators(installDir),
        QStringLiteral("-Restart") };
    if (!appExe.isEmpty())
        args << QStringLiteral("-AppExe") << QDir::toNativeSeparators(appExe);
    if (!sha256.isEmpty())
        args << QStringLiteral("-Sha256") << sha256;
    if (waitPid > 0)
        args << QStringLiteral("-WaitPid") << QString::number(waitPid);

    if (!QProcess::startDetached(QStringLiteral("powershell.exe"), args)) {
        if (error)
            *error = QStringLiteral("Could not start the updater (powershell.exe).");
        return false;
    }
    return true;
}
