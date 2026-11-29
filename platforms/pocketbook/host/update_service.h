#pragma once
#include "platform/api/reader_host_services.h"
#include "update/updater.h"
#include <QElapsedTimer>
#include <QObject>
#include <QPointer>

namespace kobalt::ui {
class ModalOverlay;
}

namespace kobalt::pocketbook {
class Host;
// Updates from inside the reader (Settings > About > Manage updates), for this fork's own
// PocketBook releases. The reader's update controls are shared code; this is the host's half:
// Wi-Fi through the firmware, the device kept awake while a job runs, the job ended at a standby
// or a USB plug, the progress on screen, and what the launcher did with the last update. The
// work itself is update/ (plain Qt, on a worker thread); the launcher (device/kobalt.app) swaps
// the unpacked package in at the next start. See doc/pocketbook-notes.md.
class UpdateService final : public QObject {
public:
    // root: applications/kobalt. report and trial: what the launcher left for this start, read
    // before the event loop runs (main).
    UpdateService(Host *host, const QString &root, update::LauncherReport report, bool trial);
    // The update check, and the first page's part in an update: the page is what tells the
    // launcher that the version it swapped in works.
    void attach(ReaderHostServices &services);
    // EVT_BACKGROUND, which precedes a standby and a USB plug alike: the job ends where it is,
    // and what it downloaded stays for the next try.
    void suspend();
    // A dialog of this service is up: the page buttons rest.
    bool dialogVisible() const;

private:
    void check(UpdateChannel channel, UpdateCheckMode mode, UpdateOffer offer);
    void install(const update::Release &release);
    void startInstall();
    void firstPage(std::function<void()> after);
    void setBusy(bool busy);
    void showProgress(const QString &text);
    void showOutcome(const QString &text, bool retry);
    void closeBookForInstall();
    void closeDialog();
    QString versionName(const QString &version) const;

    Host *const host;
    update::Updater updater;
    update::LauncherReport report;
    bool trial;
    update::Release release;
    QPointer<ui::ModalOverlay> dialog;
    // The progress line on screen, and when it was last changed: the panel is e-ink.
    update::Phase shownPhase = update::Phase::Download;
    int shownPercent = -1;
    QElapsedTimer shownAt;
    bool cancelledByUser = false, suspended = false;
    // The update is staged and the book is on its way out, so that the launcher installs it.
    bool bookClosing = false;
};
}
