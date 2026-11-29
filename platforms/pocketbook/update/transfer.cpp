#include "transfer.h"
#include <QBuffer>
#include <QCryptographicHash>
#include <QEventLoop>
#include <QFile>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <unistd.h>

namespace kobalt::pocketbook::update {
Source Source::github()
{
    return { QUrl(QStringLiteral("https://api.github.com/repos/glaucon1984/kobalt/releases")),
             QUrl(QStringLiteral("https://github.com/glaucon1984/kobalt/releases/download/")) };
}

Transfer::Transfer(Source from, StopFlag flag)
    : source(std::move(from)),
      stop(flag ? std::move(flag) : std::make_shared<std::atomic_bool>(false))
{
}

// HTTPS only, also after a redirect (GitHub sends a release asset on to its storage host). The
// one exception is the origin of the release list itself, which is plain HTTP only in the tests.
bool Transfer::permitted(const QUrl &url) const
{
    return url.scheme() == QLatin1String("https")
            || (url.scheme() == source.releases.scheme() && url.host() == source.releases.host()
                && url.port() == source.releases.port());
}

Transfer::Outcome Transfer::get(QUrl url, Sink sink, QString &error, const Progress &progress)
{
    networkFailure = false;
    error.clear();
    for (int hop = 0; hop <= 5; ++hop) {
        if (!permitted(url)) {
            error = QStringLiteral("Insecure update address");
            return Outcome::Failed;
        }
        if (cancelled()) {
            error = QStringLiteral("Update cancelled");
            return Outcome::Failed;
        }
        QNetworkRequest request(url);
        request.setRawHeader("User-Agent", "Kobalt-PocketBook-Updater");
        request.setRawHeader("Accept", "application/vnd.github+json, application/octet-stream");
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                             QNetworkRequest::ManualRedirectPolicy);
        if (sink.held > 0)
            request.setRawHeader("Range", "bytes=" + QByteArray::number(sink.held) + "-");
        auto *reply = network.get(request);
        reply->setReadBufferSize(256 * 1024);
        QEventLoop loop;
        qint64 written = sink.held;
        bool bodyStarted = false, rangeRefused = false;
        QTimer silence;
        silence.setSingleShot(true);
        const auto drain = [&] {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            while (reply->bytesAvailable() > 0) {
                const auto bytes = reply->read(64 * 1024);
                if (bytes.isEmpty())
                    break;
                silence.start(silenceLimitMs);
                if ((status != 200 && status != 206) || !error.isEmpty())
                    continue;
                if (!bodyStarted) {
                    bodyStarted = true;
                    if (status == 200 && sink.held > 0) {
                        // The whole file, not the rest of it: start over.
                        if (!sink.restart || !sink.restart()) {
                            error = QStringLiteral("Could not restart the update download");
                            reply->abort();
                            break;
                        }
                        written = 0;
                    } else if (status == 206) {
                        const auto range = reply->rawHeader("Content-Range");
                        if (sink.held <= 0
                            || !range.startsWith("bytes " + QByteArray::number(sink.held) + "-")) {
                            error = QStringLiteral("Unexpected part of the update download");
                            reply->abort();
                            break;
                        }
                    }
                }
                if (bytes.size() > sink.limit - written
                    || sink.device->write(bytes) != bytes.size()) {
                    error = QStringLiteral("The update is larger than announced or could not be "
                                           "written");
                    reply->abort();
                    break;
                }
                written += bytes.size();
                if (progress)
                    progress(Phase::Download, written, sink.limit);
            }
        };
        QObject::connect(reply, &QIODevice::readyRead, &loop, drain);
        QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        QObject::connect(&silence, &QTimer::timeout, &loop, [&] {
            networkFailure = true;
            error = QStringLiteral("The update server stopped answering");
            reply->abort();
        });
        // A cancel comes from another thread (the GUI's Cancel, a standby, a USB plug).
        QTimer watch;
        QObject::connect(&watch, &QTimer::timeout, &loop, [&] {
            if (cancelled() && error.isEmpty()) {
                error = QStringLiteral("Update cancelled");
                reply->abort();
            }
        });
        watch.start(100);
        silence.start(silenceLimitMs);
        if (!reply->isFinished())
            loop.exec();
        if (error.isEmpty())
            drain();
        const auto redirect = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 416 && sink.held > 0)
            rangeRefused = true;
        // A refusal is an answer, reported below by its status; a connection that failed or
        // broke off in the middle of the content is what another try can mend.
        else if (error.isEmpty() && reply->error() != QNetworkReply::NoError && status < 300) {
            networkFailure = true;
            error = reply->errorString();
        }
        delete reply;
        if (rangeRefused)
            return Outcome::RangeRefused;
        if (!error.isEmpty())
            return Outcome::Failed;
        if (status >= 300 && status < 400 && !redirect.isEmpty()) {
            url = url.resolved(redirect);
            continue;
        }
        if (status == 200 || status == 206)
            return Outcome::Done;
        error = QStringLiteral("Unexpected update HTTP status %1").arg(status);
        return Outcome::Failed;
    }
    error = QStringLiteral("Too many update redirects");
    return Outcome::Failed;
}

bool Transfer::list(QByteArray &json, QString &error)
{
    QUrl url = source.releases;
    url.setQuery(QStringLiteral("per_page=50"));
    QBuffer body;
    body.open(QIODevice::ReadWrite);
    const auto outcome = get(url, { &body, 4 * 1024 * 1024, 0, {} }, error, {});
    json = body.data();
    return outcome == Outcome::Done;
}

bool Transfer::download(const Release &release, QFile &file, QString &error,
                        const Progress &progress)
{
    error.clear();
    if (!release.valid() || release.size <= 0 || release.size > maxPackageSize
        || release.sha256.size() != 32 || parseTag(release.tag).text() != release.version) {
        error = QStringLiteral("No verified update selected");
        return false;
    }
    if (!file.isOpen() || !file.isReadable() || !file.isWritable() || file.isSequential()) {
        error = QStringLiteral("Invalid update download file");
        return false;
    }
    const auto restart = [&file] { return file.resize(0) && file.seek(0); };
    // A part that cannot be the start of this package is not worth keeping.
    if (file.size() > release.size && !restart()) {
        error = file.errorString();
        return false;
    }
    if (progress)
        progress(Phase::Download, file.size(), release.size);
    if (file.size() < release.size) {
        const auto url = source.assets.resolved(
                QUrl(release.tag + QLatin1Char('/') + QLatin1String(packageName)));
        for (int attempt = 0;; ++attempt) {
            if (!file.seek(file.size())) {
                error = file.errorString();
                return false;
            }
            const auto outcome =
                    get(url, { &file, release.size, file.size(), restart }, error, progress);
            // Written and flushed whatever the outcome: the next try continues after it.
            const bool flushed = file.flush() && fsync(file.handle()) == 0;
            if (outcome == Outcome::RangeRefused && attempt == 0 && restart())
                continue;
            if (outcome != Outcome::Done) {
                if (error.isEmpty())
                    error = QStringLiteral("Could not continue the update download");
                return false;
            }
            if (!flushed) {
                error = file.errorString();
                return false;
            }
            break;
        }
    }
    if (file.size() != release.size) {
        // A connection that closed early leaves a part to continue from.
        networkFailure = file.size() < release.size;
        error = QStringLiteral("The update download is incomplete");
        return false;
    }
    if (progress)
        progress(Phase::Verify, 0, release.size);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray buffer(256 * 1024, '\0');
    qint64 checked = 0;
    if (!file.seek(0)) {
        error = file.errorString();
        return false;
    }
    while (checked < release.size) {
        if (cancelled()) {
            error = QStringLiteral("Update cancelled");
            return false;
        }
        const auto count = file.read(buffer.data(), buffer.size());
        if (count <= 0) {
            error = file.errorString();
            return false;
        }
        hash.addData(QByteArray::fromRawData(buffer.constData(), int(count)));
        checked += count;
        if (progress)
            progress(Phase::Verify, checked, release.size);
    }
    if (hash.result() != release.sha256) {
        // Nothing of a file that fails its checksum is worth continuing from.
        restart();
        error = QStringLiteral("The update download does not match the release");
        return false;
    }
    return file.seek(0);
}
} // namespace kobalt::pocketbook::update
