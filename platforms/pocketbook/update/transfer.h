#pragma once
#include "release.h"
#include <QNetworkAccessManager>
#include <QUrl>
#include <atomic>
#include <functional>
#include <memory>

class QFile;
class QIODevice;

namespace kobalt::pocketbook::update {
enum class Phase { Download, Verify, Unpack };
using Progress = std::function<void(Phase, qint64 completed, qint64 total)>;

struct Source
{
    // GitHub's list of the fork's releases, and the folder its release assets download from.
    QUrl releases, assets;

    static Source github();
};

// The network half of an update, for the update worker. Every call blocks in a local event loop:
// the calling thread needs an event dispatcher and must not be the GUI thread. Nothing here
// writes anything but the file the caller hands in.
class Transfer
{
public:
    using StopFlag = std::shared_ptr<std::atomic_bool>;
    // `stop` lets another thread end the calls of a transfer that lives on the worker.
    explicit Transfer(Source source = Source::github(), StopFlag stop = {});
    // The first page of the release list, newest first.
    bool list(QByteArray &json, QString &error);
    // The release's package into `file`, which is open for reading and writing. Bytes already in
    // the file are kept and the transfer continues after them when the server agrees to; the
    // whole file is then checked against the release's size and SHA-256.
    bool download(const Release &release, QFile &file, QString &error,
                  const Progress &progress = {});

    // From any thread: ends the call in progress and every later one.
    void cancel() { stop->store(true); }

    bool cancelled() const { return stop->load(); }

    // The last failure was the connection's, not the content's: trying again can help.
    bool networkFailed() const { return networkFailure; }

    // A silent server ends a transfer after this long. Tests shorten it.
    int silenceLimitMs = 60000;

private:
    struct Sink
    {
        QIODevice *device;
        // The most the device may hold, and what it held when the request went out.
        qint64 limit, held = 0;
        // Empties the device: the server sent the whole file although a part was asked for.
        std::function<bool()> restart;
    };
    enum class Outcome { Done, Failed, RangeRefused };

    Outcome get(QUrl url, Sink sink, QString &error, const Progress &progress);
    bool permitted(const QUrl &url) const;

    const Source source;
    QNetworkAccessManager network;
    const StopFlag stop;
    bool networkFailure = false;
};
} // namespace kobalt::pocketbook::update
