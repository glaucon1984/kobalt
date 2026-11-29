#pragma once
#include "release.h"
#include "stage.h"
#include "transfer.h"
#include <QObject>
#include <QPointer>
#include <functional>

class QThread;

namespace kobalt::pocketbook::update {
// Runs `work` on a thread of its own, which is deleted once it has ended. (QThread::create is
// not in the PocketBook's Qt: it needs std::future, which that toolchain's library lacks.)
QThread *startWork(std::function<void()> work);

// Runs one update job at a time on a worker thread and answers on its own thread (the GUI's):
// the network waits and every storage write of an update stay off the thread that turns pages.
class Updater final : public QObject
{
public:
    struct Environment
    {
        Layout layout;
        Version installed;
        Source source = Source::github();
    };

    explicit Updater(Environment environment, QObject *parent = nullptr);
    // Ends the job in progress and waits for its thread.
    ~Updater() override;

    enum class CheckState {
        Failed,
        // Nothing newer is published.
        Current,
        // The newest release is already unpacked and waits for the next start.
        Staged,
        Available,
    };

    struct CheckResult
    {
        CheckState state = CheckState::Failed;
        Release release;
        // The launcher took this version out again after it failed to show a page.
        bool rolledBackBefore = false;
        QString error;
    };

    // False, and nothing happens, while another job runs.
    bool check(bool prereleases, std::function<void(CheckResult)> done);

    enum class InstallState { Staged, Cancelled, Failed };

    struct InstallResult
    {
        InstallState state = InstallState::Failed;
        // The connection failed: the part that arrived is kept and the next try continues it.
        bool canRetry = false;
        QString error;
    };

    // Downloads, verifies and unpacks the release for the launcher. `progress` gets a phase and
    // a percentage each time one of them changes.
    bool install(const Release &release, std::function<void(Phase, int percent)> progress,
                 std::function<void(InstallResult)> done);

    // Ends the job in progress; its `done` still runs, with Cancelled or Failed.
    void cancel();

    bool busy() const { return running; }

    const Environment &environment() const { return env; }

private:
    void run(std::function<void(Transfer &)> job);
    // Runs `call` on this object's thread, unless the object is gone by then.
    void post(std::function<void()> call);

    const Environment env;
    QPointer<QThread> thread;
    // From the start of a job until its answer is delivered on this thread.
    bool running = false;
    Transfer::StopFlag stop;
};
} // namespace kobalt::pocketbook::update
