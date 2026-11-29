#include "updater.h"
#include <QDir>
#include <QFile>
#include <QStorageInfo>
#include <QThread>

namespace kobalt::pocketbook::update {
namespace {
class Work final : public QThread
{
public:
    explicit Work(std::function<void()> work) : work(std::move(work)) { }

protected:
    void run() override { work(); }

private:
    const std::function<void()> work;
};
} // namespace

QThread *startWork(std::function<void()> work)
{
    auto *thread = new Work(std::move(work));
    thread->setObjectName(QStringLiteral("pocketbook-update"));
    QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
    return thread;
}

Updater::Updater(Environment environment, QObject *parent)
    : QObject(parent), env(std::move(environment))
{
}

Updater::~Updater()
{
    cancel();
    if (thread)
        thread->wait();
}

void Updater::cancel()
{
    if (stop)
        stop->store(true);
}

void Updater::post(std::function<void()> call)
{
    QMetaObject::invokeMethod(this, std::move(call), Qt::QueuedConnection);
}

void Updater::run(std::function<void(Transfer &)> job)
{
    // The thread of the job before this one has posted its answer and is on its way out.
    if (thread)
        thread->wait();
    running = true;
    stop = std::make_shared<std::atomic_bool>(false);
    // The transfer and its network manager are made on the worker, which they belong to.
    thread = startWork([source = env.source, flag = stop, job = std::move(job)] {
        Transfer transfer(source, flag);
        job(transfer);
    });
}

bool Updater::check(bool prereleases, std::function<void(CheckResult)> done)
{
    if (busy())
        return false;
    run([this, prereleases, done = std::move(done), layout = env.layout,
         installed = env.installed](Transfer &transfer) {
        CheckResult result;
        QByteArray json;
        if (transfer.list(json, result.error)) {
            switch (selectRelease(json, installed, prereleases, result.release)) {
            case Selection::Invalid:
                result.error = QStringLiteral("Invalid release list");
                break;
            case Selection::Current:
                result.state = CheckState::Current;
                break;
            case Selection::Found:
                result.state = stagedVersion(layout) == result.release.version
                        ? CheckState::Staged
                        : CheckState::Available;
                result.rolledBackBefore = skippedVersion(layout) == result.release.version;
                break;
            }
        }
        post([this, done, result] {
            running = false;
            done(result);
        });
    });
    return true;
}

bool Updater::install(const Release &release, std::function<void(Phase, int)> progress,
                      std::function<void(InstallResult)> done)
{
    if (busy())
        return false;
    run([this, release, progress = std::move(progress), done = std::move(done),
         layout = env.layout](Transfer &transfer) {
        InstallResult result;
        const auto finish = [&] {
            if (result.state != InstallState::Staged && transfer.cancelled())
                result.state = InstallState::Cancelled;
            post([this, done, result] {
                running = false;
                done(result);
            });
        };
        // One call per phase and percent, not one per block that arrives.
        int lastPhase = -1, lastPercent = -1;
        const auto report = [&](Phase phase, qint64 completed, qint64 total) {
            const int percent =
                    total > 0 ? int(qBound(qint64(0), completed * 100 / total, qint64(100))) : 0;
            if (int(phase) == lastPhase && percent == lastPercent)
                return;
            lastPhase = int(phase);
            lastPercent = percent;
            if (progress)
                post([progress, phase, percent] { progress(phase, percent); });
        };
        const auto path = downloadPath(layout, release);
        removeDownloads(layout, path);
        QFile package(path);
        if (!QDir().mkpath(layout.downloads()) || !package.open(QIODevice::ReadWrite)) {
            result.error = QStringLiteral("Could not write the update download");
            finish();
            return;
        }
        // The package, what it unpacks to (a little over twice its size) and room to spare.
        const QStorageInfo storage(layout.downloads());
        const qint64 needed = 4 * release.size - package.size();
        if (storage.isValid() && storage.bytesAvailable() >= 0
            && storage.bytesAvailable() < needed) {
            result.error = QStringLiteral("Not enough free space for the update");
            finish();
            return;
        }
        if (!transfer.download(release, package, result.error, report)) {
            result.canRetry = transfer.networkFailed();
            finish();
            return;
        }
        const bool staged = stagePackage(package, layout, release, result.error, report,
                                         [&transfer] { return transfer.cancelled(); });
        package.close();
        // A cancelled unpack keeps the verified package for the next try; a package that was
        // unpacked, or that cannot be, is of no further use.
        if (staged || !transfer.cancelled())
            removeDownloads(layout);
        if (staged)
            result.state = InstallState::Staged;
        finish();
    });
    return true;
}
} // namespace kobalt::pocketbook::update
