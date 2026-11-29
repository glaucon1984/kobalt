#pragma once
#include <QtGlobal>
#include <functional>

namespace kobalt::pocketbook {
// The firmware's task manager restarts when it is asked to reload the lock image (its process id
// is a new one after every EVT_CONFIGCHANGED, seen 2026-11-29), which takes it most of a second.
// A lock asked for in that time reaches nobody: the double press of the power button does
// nothing. A lock asked for just before the reload request is worse, the task manager then
// restarts with the device locked, which is the half-asleep standby.
//
// libinkview asks for the lock with SendGlobalRequest(REQ_KEYLOCK), a function it calls through
// its procedure linkage table. This executable defines a function of that name, which the dynamic
// linker binds libinkview's calls to, and passes every request on to the library's own. So a
// lock request that leaves from this process is seen here: it is logged, it holds the reload
// requests back for the seconds after it, and one that arrives while the task manager restarts
// is kept and passed on once the task manager is back. A lock the firmware's monitor asks for by
// itself never comes this way; the log of a standby says which it was.

// How the library's own function was found, for the log at start; false when it was not, in
// which case the requests of this process reach nobody (logged as an error).
bool lockRequestsReady();
// Milliseconds since the last lock request that passed through this process; -1 when none has.
qint64 lockRequestAge();
// From the reload request (worker thread, right before the event is sent, and again when the
// event was not sent after all): the task manager is about to restart.
void taskManagerRestarting(bool restarting);
// The task manager is back (GUI thread), `ms` after the reload request, or was not seen again
// within the time allowed (task <= 0): a lock that was kept is passed on a moment later.
void taskManagerBack(int task, qint64 ms);
// EVT_BACKGROUND: the lock happened. A kept or repeated request is dropped.
void lockRequestsStandby(bool begun);
// Called on the GUI thread with true while a lock request is being kept (the host stays awake
// for it: a suspended device runs no timers), false once it is settled.
void setLockWaitingHandler(std::function<void(bool)> handler);
}
