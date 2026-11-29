#include "lock_requests.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTimer>
#include <atomic>
#include <dlfcn.h>
#include <inkview.h>
#include <time.h>

namespace kobalt::pocketbook {
namespace {
using Request = int (*)(int);

qint64 nowMs() {
    timespec time{};
    clock_gettime(CLOCK_MONOTONIC, &time);
    return qint64(time.tv_sec) * 1000 + time.tv_nsec / 1000000;
}

// libinkview's own SendGlobalRequest: looked up in the library itself, since the name alone now
// leads back here.
Request firmwareRequest() {
    static const Request found = [] {
        Request request = nullptr;
        if (void *library = dlopen("libinkview.so", RTLD_NOW | RTLD_NOLOAD))
            request = reinterpret_cast<Request>(dlsym(library, "SendGlobalRequest"));
        if (!request || request == &SendGlobalRequest)
            request = reinterpret_cast<Request>(dlsym(RTLD_NEXT, "SendGlobalRequest"));
        return request == &SendGlobalRequest ? nullptr : request;
    }();
    return found;
}

// A restart was seen to take 0.6 to 0.9 s; after this long nothing is kept back any more.
const qint64 restartLimitMs = 3000;
// From the task manager's process being there to its listening for requests: not known, so the
// kept lock is passed on a moment after the process appears and once more if no standby follows.
const int settleMs = 300;
const int repeatAfterMs = 1500;
const int attemptsAllowed = 2;

std::atomic<qint64> lastLockRequestMs{-1};
std::atomic<bool> restarting{false};
std::atomic<qint64> restartBeganMs{0};
std::atomic<bool> lockKept{false};
std::atomic<qint64> lockKeptMs{0};
std::atomic<bool> standby{false};
// GUI thread only.
std::function<void(bool)> waitingHandler;
bool waiting = false;
int attempts = 0;

void setWaiting(bool on) {
    if (waiting == on)
        return;
    waiting = on;
    if (waitingHandler)
        waitingHandler(on);
}

// GUI thread. The kept lock goes to the task manager now; if no standby follows, once more.
void passOn() {
    if (standby.load() || !lockKept.load()) {
        lockKept = false;
        setWaiting(false);
        return;
    }
    const Request request = firmwareRequest();
    ++attempts;
    const int result = request ? request(REQ_KEYLOCK) : -1;
    lastLockRequestMs = nowMs();
    qInfo("kobalt-pb: kept lock request passed on %lld ms after it was asked (try %d, result %d)",
          static_cast<long long>(nowMs() - lockKeptMs.load()), attempts, result);
    QTimer::singleShot(repeatAfterMs, QCoreApplication::instance(), [] {
        if (standby.load() || !lockKept.load() || attempts >= attemptsAllowed) {
            if (!standby.load() && lockKept.load())
                qWarning("kobalt-pb: kept lock request passed on %d times and no standby followed", attempts);
            lockKept = false;
            setWaiting(false);
            return;
        }
        passOn();
    });
}

int handle(int param) {
    const Request request = firmwareRequest();
    if (param != REQ_KEYLOCK)
        return request ? request(param) : 0;
    const qint64 now = nowMs();
    const bool restart = restarting.load() && now - restartBeganMs.load() < restartLimitMs;
    if (restart && !standby.load()) {
        // Nobody would hear it now. Kept until the task manager is back (taskManagerBack).
        if (!lockKept.exchange(true)) {
            lockKeptMs = now;
            QMetaObject::invokeMethod(QCoreApplication::instance(), [] {
                attempts = 0;
                setWaiting(true);
            }, Qt::QueuedConnection);
        }
        qInfo("kobalt-pb: lock asked for %lld ms into a restart of the task manager: kept until it is back",
              static_cast<long long>(now - restartBeganMs.load()));
        return 1;
    }
    lastLockRequestMs = now;
    const int result = request ? request(param) : -1;
    qInfo("kobalt-pb: lock asked for by this process (result %d)", result);
    return result;
}
}

bool lockRequestsReady() {
    return firmwareRequest() != nullptr;
}

qint64 lockRequestAge() {
    const qint64 last = lastLockRequestMs.load();
    return last < 0 ? -1 : nowMs() - last;
}

void taskManagerRestarting(bool on) {
    if (on)
        restartBeganMs = nowMs();
    restarting = on;
}

void taskManagerBack(int task, qint64 ms) {
    restarting = false;
    if (task > 0)
        qInfo("kobalt-pb: task manager back as task %d, %lld ms after the reload request", task,
              static_cast<long long>(ms));
    else
        qWarning("kobalt-pb: task manager not seen again %lld ms after the reload request", static_cast<long long>(ms));
    if (lockKept.load() && !standby.load())
        QTimer::singleShot(task > 0 ? settleMs : 0, QCoreApplication::instance(), [] { passOn(); });
}

void lockRequestsStandby(bool begun) {
    standby = begun;
    if (begun) {
        lockKept = false;
        setWaiting(false);
    }
}

void setLockWaitingHandler(std::function<void(bool)> handler) {
    waitingHandler = std::move(handler);
}
}

// Bound by the dynamic linker to libinkview's own calls of this name (see lock_requests.h).
extern "C" int SendGlobalRequest(int param) {
    return kobalt::pocketbook::handle(param);
}
