#include "update_service.h"
#include "host.h"
#include "support/strings.h"
#include "ui/dialogs/modals.h"
#include <QLabel>
#include <QPushButton>
#include <QThread>
#include <QTimer>
#include <inkview.h>
#include <memory>
#include <utility>

namespace kobalt::pocketbook {
namespace {
bool networkUp() {
    return (QueryNetwork() & NET_CONNECTED) != 0;
}
QString megabytes(qint64 bytes) {
    return QString::number(qMax<qint64>(1, (bytes + 512 * 1024) / (1024 * 1024)));
}
}

UpdateService::UpdateService(Host *owner, const QString &root, update::LauncherReport launcher, bool pending)
    : QObject(owner), host(owner),
      updater({update::Layout{root}, update::parseVersion(QStringLiteral(KOBALT_PB_VERSION)),
               update::Source::github()},
              this),
      report(std::move(launcher)), trial(pending) {
}

QString UpdateService::versionName(const QString &version) const {
    return QStringLiteral("Kobalt for PocketBook %1").arg(version);
}

void UpdateService::attach(ReaderHostServices &services) {
    QPointer<UpdateService> self(this);
    services.firstPagePainted = [self](std::function<void()> after) {
        if (self)
            self->firstPage(std::move(after));
        else
            after();
    };
    // A build that does not know its own version cannot tell which release is newer: the
    // reader then shows no update controls, as before.
    if (!updater.environment().installed.valid())
        return;
    services.checkForUpdate = [self](UpdateChannel channel, UpdateCheckMode mode, UpdateOffer offer) {
        if (self)
            self->check(channel, mode, std::move(offer));
        else
            offer(strings::get("about.update_failed"), {});
    };
}

void UpdateService::setBusy(bool busy) {
    if (host->updateBusy == busy)
        return;
    host->updateBusy = busy;
    host->updateKeepAwake();
}

bool UpdateService::dialogVisible() const {
    return dialog && dialog->isVisible();
}

// Beta and Stable take the fork's published PocketBook releases; Nightly also those marked
// pre-release on GitHub, which is how a build can be tried from the device before it is released.
void UpdateService::check(UpdateChannel channel, UpdateCheckMode mode, UpdateOffer offer) {
    const bool manual = mode == UpdateCheckMode::Manual;
    if (updater.busy()) {
        offer(strings::get("about.update_failed"), {});
        return;
    }
    // Awake from here: the device light-sleeps seconds after the tap, whatever is in progress.
    setBusy(true);
    // After the caller returned, as KOSync's connection is made: NetConnect blocks, behind the
    // firmware's own network dialog when it has to ask. The daily check never turns Wi-Fi on
    // (the reader asks for it only while Wi-Fi is connected; it may have dropped since).
    QTimer::singleShot(0, this, [this, channel, manual, offer] {
        const bool connected = networkUp() || (manual && Host::connectNetwork(true));
        const bool started = connected && updater.check(
                channel == UpdateChannel::Nightly, [this, manual, offer](update::Updater::CheckResult result) {
                    using State = update::Updater::CheckState;
                    setBusy(false);
                    const auto installed = updater.environment().installed.text();
                    switch (result.state) {
                    case State::Failed:
                        qWarning("kobalt-pb: update check failed: %s", qPrintable(result.error));
                        offer(strings::get("about.update_failed"), {});
                        return;
                    case State::Current:
                        qInfo("kobalt-pb: update check: %s is the newest", qPrintable(installed));
                        offer(strings::get("about.update_current"), {});
                        return;
                    case State::Staged:
                        qInfo("kobalt-pb: update check: %s is staged", qPrintable(result.release.version));
                        offer(QStringLiteral("%1 is downloaded. It is installed the next time you open a book.")
                                      .arg(versionName(result.release.version)),
                              {});
                        return;
                    case State::Available:
                        break;
                    }
                    qInfo("kobalt-pb: update check: %s available, %lld bytes%s", qPrintable(result.release.tag),
                          static_cast<long long>(result.release.size),
                          result.rolledBackBefore ? ", rolled back before" : "");
                    // A version the launcher took out again is not offered unasked a second time.
                    if (!manual && result.rolledBackBefore) {
                        offer(strings::get("about.update_current"), {});
                        return;
                    }
                    QString text = QStringLiteral("%1 is available; this is %2. It downloads now, %3 MB. The book "
                                                  "then closes, and the update is installed when you open a "
                                                  "book again.")
                                           .arg(versionName(result.release.version), installed,
                                                megabytes(result.release.size));
                    if (result.rolledBackBefore)
                        text += QStringLiteral(" It was installed before and taken out again, because it did not "
                                               "get as far as showing a page.");
                    offer(text, [self = QPointer<UpdateService>(this), chosen = result.release] {
                        if (self)
                            self->install(chosen);
                    });
                });
        if (!started) {
            // Unless another job is what kept this one from starting: that one still needs it.
            if (!updater.busy())
                setBusy(false);
            offer(strings::get(connected ? "about.update_failed" : "about.update_wifi_failed"), {});
        }
    });
}

void UpdateService::install(const update::Release &chosen) {
    if (updater.busy() || !host->readerWidget())
        return;
    release = chosen;
    startInstall();
}

void UpdateService::startInstall() {
    cancelledByUser = suspended = false;
    shownPercent = -1;
    setBusy(true);
    showProgress(strings::get("about.update_prepare"));
    qInfo("kobalt-pb: update %s: download starts", qPrintable(release.tag));
    QTimer::singleShot(0, this, [this] {
        if (cancelledByUser || updater.busy()) {
            if (!updater.busy())
                setBusy(false);
            return;
        }
        // The firmware drops Wi-Fi about two minutes after a connection, so it may be gone since
        // the check found the release.
        if (!networkUp() && !Host::connectNetwork(true)) {
            setBusy(false);
            showOutcome(strings::get("about.update_wifi_failed"), true);
            return;
        }
        const bool started = updater.install(
                release,
                [this](update::Phase phase, int percent) {
                    // The panel is e-ink: a new line for each phase, and within one every five
                    // percent at most, no more often than every second and a half.
                    if (!dialog || cancelledByUser ||
                        (phase == shownPhase && shownPercent >= 0 &&
                         (percent - shownPercent < 5 || shownAt.elapsed() < 1500)))
                        return;
                    shownPhase = phase;
                    shownPercent = percent;
                    shownAt.start();
                    const char *key = phase == update::Phase::Download ? "about.update_download"
                                      : phase == update::Phase::Verify ? "about.update_verify"
                                                                       : "about.update_unpack";
                    showProgress(strings::get(key) + QStringLiteral(" %1 %").arg(percent));
                },
                [this](update::Updater::InstallResult result) {
                    using State = update::Updater::InstallState;
                    setBusy(false);
                    qInfo("kobalt-pb: update %s: %s%s%s", qPrintable(release.tag),
                          result.state == State::Staged      ? "staged for the next start"
                          : result.state == State::Cancelled ? "cancelled"
                                                             : "failed: ",
                          qPrintable(result.state == State::Failed ? result.error : QString()),
                          suspended ? " (standby or USB)" : "");
                    if (result.state == State::Staged)
                        closeBookForInstall();
                    else if (cancelledByUser)
                        closeDialog();
                    else if (suspended)
                        showOutcome(QStringLiteral("The update stopped when the device went to sleep or was "
                                                   "connected to a computer. What was downloaded is kept."),
                                    true);
                    else if (result.canRetry)
                        showOutcome(strings::get("about.update_download_failed"), true);
                    else
                        showOutcome(QStringLiteral("Kobalt couldn’t install the update. %1.").arg(result.error),
                                    false);
                });
        if (!started) {
            setBusy(false);
            showOutcome(strings::get("about.update_failed"), false);
        }
    });
}

// The package is unpacked and the launcher installs it at its next start, which the binary
// cannot bring about while it runs: the book closes by itself, as a Kobo restarts, so that the
// next book opened is read with the new version. The card says so for a few seconds first (or
// until OK), with the device kept awake, since a suspended CPU runs no timers.
void UpdateService::closeBookForInstall() {
    const auto close = [this] {
        if (std::exchange(bookClosing, true))
            return;
        qInfo("kobalt-pb: update %s: closing the book, the launcher installs at the next start",
              qPrintable(release.tag));
        setBusy(false);
        // As the Home key: the reader saves and the app ends.
        host->close();
    };
    closeDialog();
    auto *reader = host->readerWidget();
    if (!reader) {
        close();
        return;
    }
    auto *notice = new ui::NoticeModal(
            reader,
            {QStringLiteral("%1 is downloaded. The book closes now, and the update is installed when you open "
                            "a book again.")
                     .arg(versionName(release.version)),
             strings::get("about.update_title"), {}},
            {strings::get("common.ok"), "closePocketbookUpdate"});
    notice->setObjectName("pocketbookUpdateOutcome");
    dialog = notice;
    connect(notice->primaryButton(), &QPushButton::clicked, this, close);
    notice->show();
    notice->raise();
    notice->primaryButton()->setFocus();
    setBusy(true);
    QTimer::singleShot(4000, this, close);
}

void UpdateService::suspend() {
    if (!updater.busy())
        return;
    suspended = true;
    updater.cancel();
    qInfo("kobalt-pb: update job ended for a standby or a USB plug");
}

// One card for the whole job, parented to the reader window like the reader's own notices; only
// its line of text changes while the job runs.
void UpdateService::showProgress(const QString &text) {
    auto *progress = dialog && dialog->objectName() == QLatin1String("pocketbookUpdateProgress")
                             ? static_cast<ui::NoticeModal *>(dialog.data())
                             : nullptr;
    if (progress) {
        progress->descriptionLabel()->setText(text);
        return;
    }
    closeDialog();
    auto *reader = host->readerWidget();
    if (!reader)
        return;
    progress = new ui::NoticeModal(reader, {text, strings::get("about.update_title"), {}},
                                   {strings::get("common.cancel"), "cancelPocketbookUpdate"});
    progress->setObjectName("pocketbookUpdateProgress");
    dialog = progress;
    connect(progress->primaryButton(), &QPushButton::clicked, this, [this] {
        if (cancelledByUser)
            return;
        cancelledByUser = true;
        qInfo("kobalt-pb: update cancelled from the dialog");
        updater.cancel();
        // The job answers within a moment and the card goes; without a job there is no answer.
        if (!updater.busy())
            closeDialog();
    });
    progress->show();
    progress->raise();
    progress->primaryButton()->setFocus();
}

void UpdateService::showOutcome(const QString &text, bool retry) {
    closeDialog();
    auto *reader = host->readerWidget();
    if (!reader)
        return;
    const ui::ModalContent content{text, strings::get("about.update_title"), {}};
    if (retry) {
        auto *choice = new ui::ChoiceModal(reader, content,
                                           {strings::get("about.cancel_update"), "closePocketbookUpdate"},
                                           {strings::get("about.retry_download"), "retryPocketbookUpdate"});
        dialog = choice;
        connect(choice->secondaryButton(), &QPushButton::clicked, this, [this] { closeDialog(); });
        connect(choice->primaryButton(), &QPushButton::clicked, this, [this] {
            closeDialog();
            if (!updater.busy())
                startInstall();
        });
    } else {
        auto *notice =
                new ui::NoticeModal(reader, content, {strings::get("common.ok"), "closePocketbookUpdate"});
        dialog = notice;
        connect(notice->primaryButton(), &QPushButton::clicked, this, [this] { closeDialog(); });
    }
    dialog->setObjectName("pocketbookUpdateOutcome");
    dialog->dismissed = [this] { closeDialog(); };
    dialog->show();
    dialog->raise();
    dialog->setFocus();
}

void UpdateService::closeDialog() {
    if (!dialog)
        return;
    dialog->hide();
    dialog->deleteLater();
    dialog.clear();
    // As after a KOSync dialog: the page paint that follows gets a full flash, or the card
    // leaves its ghost on the page.
    host->dialogClock.start();
}

// The reader has painted its first page. That is what an update is judged by: the launcher
// counts the starts of a version it swapped in and puts the previous one back at the third,
// unless the page appears first. Then the launcher's news of this start, once.
void UpdateService::firstPage(std::function<void()> after) {
    if (std::exchange(trial, false)) {
        qInfo("kobalt-pb: update accepted, the first page is shown");
        // Off this thread: it removes a file and flushes the storage.
        update::startWork([layout = updater.environment().layout] {
            if (!update::acceptTrial(layout))
                qWarning("kobalt-pb: could not remove the update's trial marker");
        });
    }
    const auto kind = std::exchange(report.kind, update::LauncherReport::Kind::None);
    auto *reader = host->readerWidget();
    if (kind == update::LauncherReport::Kind::None || !reader || dialog) {
        after();
        return;
    }
    using Kind = update::LauncherReport::Kind;
    const bool updated = kind == Kind::Updated;
    const QString installed = updater.environment().installed.text();
    const QString other = report.version.isEmpty() ? QStringLiteral("The other version")
                                                   : versionName(report.version);
    QString message;
    switch (kind) {
    case Kind::Updated:
        message = QStringLiteral("This is %1 now (Kobalt %2).")
                          .arg(versionName(installed), QStringLiteral(KOBALT_VERSION));
        break;
    case Kind::RolledBack:
        // Upstream's text: the new reader could not start, the previous one and the reading
        // data are back.
        message = strings::get("about.update_recovered") +
                  QStringLiteral(" %1 was taken out again; this is %2.").arg(other, installed);
        break;
    case Kind::NotInstalled:
        message = QStringLiteral("%1 could not be installed. This is still %2, and nothing of your "
                                 "reading data was touched.")
                          .arg(other, installed);
        break;
    case Kind::WentBack:
        message = QStringLiteral("%1 was taken out again, as asked. This is %2. Reading data is as "
                                 "the other version left it.")
                          .arg(other, installed);
        break;
    case Kind::None:
        break;
    }
    auto *notice = new ui::NoticeModal(
            reader, {message, updated ? QStringLiteral("Kobalt was updated") : strings::get("about.update_title"), {}},
            {strings::get("common.ok"), "closePocketbookUpdate"});
    notice->setObjectName("pocketbookUpdateNotice");
    dialog = notice;
    // The daily check waits behind the notice, so that an offer cannot land on top of it.
    auto once = std::make_shared<std::function<void()>>(std::move(after));
    const auto dismiss = [this, once] {
        closeDialog();
        if (auto call = std::exchange(*once, {}))
            call();
    };
    notice->dismissed = dismiss;
    connect(notice->primaryButton(), &QPushButton::clicked, this, dismiss);
    notice->show();
    notice->raise();
    notice->primaryButton()->setFocus();
}
}
