#include "host.h"
#include "boot_page.h"
#include "services.h"
#include "app/reader/views/opening.h"
#include "platform/api/display_refresh.h"
#include "app/reader/views/reading_page.h"
#include "dictionaries/manager.h"
#include "sleep_screen_files.h"
#include "firmware_power.h"
#include "notes_mirror.h"
#include "update_service.h"
#include "support/main_thread.h"
#include "storage/reader_storage.h"
#include "engine/engine_activity.h"
#include "reading/rendering_mode.h"
#include <QJsonObject>
#include <qpa/qplatformnativeinterface.h>
#include <inkview.h>
#include <unistd.h>
#include <QApplication>
#include <QCloseEvent>
#include <QDateTime>
#include <QDialog>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QScreen>
#include <QKeyEvent>
#include <QPointer>
#include <QDynamicPropertyChangeEvent>
#include <QLabel>
#include <QPixmap>
#include <QLineEdit>
#include <QTimer>
#include <utility>
#include <QVBoxLayout>
#include <utility>

namespace kobalt::platform {
void flashNextFrame();
void animateNextFrame(int direction);
}

namespace kobalt::pocketbook {
namespace {
// Asked at every press and key, on the way to a page turn. What the firmware does for it is not
// known, so a slow answer is logged: if these lines appear, read the state some other way.
bool usbConnectedAtInput() {
    QElapsedTimer clock;
    clock.start();
    const bool connected = IsUSBconnected() > 0;
    if (clock.nsecsElapsed() >= 2000000)
        qInfo("kobalt-pb: IsUSBconnected() took %.1f ms", clock.nsecsElapsed() / 1e6);
    return connected;
}
}
bool Host::quitting = false;
Host *Host::current = nullptr;
QElapsedTimer Host::rotationClock;

Host::Host(storage::Paths paths, EngineFontInputs fonts, QString placeholder)
    : controller(
          paths, std::move(fonts), std::move(placeholder),
          [this] {
              auto services = readerServices();
              if (updates)
                  updates->attach(services);
              return services;
          },
          &Host::rotateScreen) {
    setObjectName("pocketbookHost");
    preferencesPath = paths.preferences();
    profileDirectory = paths.directory;
    // Kobalt's font setup creates a hidden window before this one, so the platform plugin does not
    // force this window to the screen size on its own: take the whole panel explicitly.
    setGeometry(QGuiApplication::primaryScreen()->geometry());
    connect(QGuiApplication::primaryScreen(), &QScreen::geometryChanged, this, &Host::followScreen);
    // Until a book is open, Kobalt's orientation logic is not running: show the message and the
    // opening screen the way the device is held, from the gravity sensor, within what Kobalt's
    // rotation setting allows, and follow flips.
    rotateScreen(startOrientation(GetGSensorOrientation()));
    auto *native = QGuiApplication::platformNativeInterface();
    if (auto fn = native ? native->platformFunction("pbinkNotifier") : nullptr)
        if (auto *notifier = reinterpret_cast<QObject *(*)()>(fn)()) {
            connect(notifier, SIGNAL(deviceOrientation(int)), this, SLOT(deviceTurned(int)));
            connect(notifier, SIGNAL(taskBackground()), this, SLOT(taskBackground()));
            connect(notifier, SIGNAL(taskShown()), this, SLOT(taskForeground()));
            connect(notifier, SIGNAL(usbEvent(int)), this, SLOT(usbEvent(int)));
        }
    current = this;
    if (auto fn = native ? native->platformFunction("pbinkSetForegroundFilter") : nullptr)
        reinterpret_cast<void (*)(int (*)())>(fn)(&Host::quietForeground);
    powerOffWakeFallback.setSingleShot(true);
    powerOffWakeFallback.setInterval(4000);
    connect(&powerOffWakeFallback, &QTimer::timeout, this, [this] {
        if (powerOffWakeHold)
            finishWake("no power-off followed");
    });
    message = new QLabel(this);
    message->setWordWrap(true);
    message->setAlignment(Qt::AlignCenter);
    message->setMargin(48);
    addWidget(message);
    bootPage = new BootPage(this);
    addWidget(bootPage);
    openingPage = new QWidget(this);
    auto *body = new QVBoxLayout(openingPage);
    body->setContentsMargins(0, 0, 0, 0);
    // The reader's "Kobalt logo while opening books" setting; every book is a new process here,
    // so the saved value is the current one.
    opening = createEmbeddedOpening(
            openingPage, readerServices().presentation,
            storage::readPreferences(preferencesPath).object.value("show_opening_cover").toBool(true));
    body->addWidget(opening->window());
    connect(opening->window(), &QDialog::rejected, this, &QWidget::close);
    addWidget(openingPage);

    connect(&controller, &standalone::ReaderController::openingProgress, this, [this](int percent) {
        if (currentWidget() == openingPage)
            opening->setProgress(percent);
        else if (currentWidget() == bootPage)
            bootPage->setProgress(percent);
    });
    connect(&controller, &standalone::ReaderController::reopeningBook, this, [this] {
        if (currentWidget() == openingPage)
            opening->setReopening();
    });
    connect(&controller, &standalone::ReaderController::openingCover, this, [this](QImage cover) {
        bookCover = cover;
        if (currentWidget() == openingPage)
            opening->setCover(std::move(cover));
    });
    connect(&controller, &standalone::ReaderController::opened, this, [this] {
        openingBusy = false;
        updateKeepAwake();
        auto *reader = controller.window();
        // Dictionary downloads run without input: keep the device awake while the manager is busy.
        if (auto *dictionaries = reader->findChild<DictionaryManager *>()) {
            connect(dictionaries, &DictionaryManager::changed, this, [this, dictionaries] {
                const bool busy = dictionaries->busy();
                if (busy != downloadBusy) {
                    downloadBusy = busy;
                    updateKeepAwake();
                }
            });
        }
        addWidget(reader);
        reader->resize(size());
        setCurrentWidget(reader);
        reader->show();
        reader->setFocus();
        platform::setReaderRefreshWindow(reader);
        reader->checkpoint();
        qInfo("kobalt-pb: book opened");
        // From here to the end of the process: the engine's idle work keeps the device awake.
        idleWorkPoll.start();
        noteLight();
        markCurrentBook(bookPath, QFileInfo(bookPath).completeBaseName());
        // Lock image for the first standby of this book (cover decode is asynchronous: give it a
        // moment, and try again later in case it took longer).
        holdAwakeForRefresh();
        QTimer::singleShot(3000, this, &Host::primeSleepScreen);
    });
    connect(&controller, &standalone::ReaderController::failed, this, [this](const QString &error) {
        openingBusy = false;
        updateKeepAwake();
        qWarning("kobalt-pb: opening failed: %s", qPrintable(error));
        showMessage(error + "\n\n" + tr("Tap or press a key to leave."));
    });
    // The reader is going away: nothing of this host must be painted any more (the opening page
    // would flash, rotated back to the start orientation by Kobalt's orientation restore).
    connect(&controller, &standalone::ReaderController::retiring, this, [this] {
        downloadBusy = openingBusy = false;
        updateKeepAwake();
        quitting = true;
        setUpdatesEnabled(false);
        markCurrentBook({});
    });
    connect(&controller, &standalone::ReaderController::closed, this, [this] {
        qInfo("kobalt-pb: book closed");
        quitting = true;
        setUpdatesEnabled(false);
        markCurrentBook({});
        // The highlights made in this session into the firmware's Notes: the home screen is next.
        // Their pages were asked for when the reader was told to close (eventFilter).
        {
            mainthread::AllowBlocking allow("closing");
            mirrorHighlights(profileDirectory, "close", bookPath, notePages);
        }
        // Standby and power-off from the library are the firmware's business: its own screens
        // from here on, whatever Kobalt showed while the book was open.
        leaveFirmwareScreens(firmwareCover(), "close");
        if (closing)
            close();
        else
            qApp->quit();
    });
    qApp->installEventFilter(this);
    inputSettle.setSingleShot(true);
    inputSettle.setInterval(2000);
    connect(&inputSettle, &QTimer::timeout, this, [this] {
        inputBusy = false;
        updateKeepAwake();
    });
    idleWorkPoll.setInterval(250);
    connect(&idleWorkPoll, &QTimer::timeout, this, &Host::pollIdleWork);
    sleepRefreshTimer.setSingleShot(true);
    sleepRefreshTimer.setInterval(300);
    connect(&sleepRefreshTimer, &QTimer::timeout, this, [this] { refreshSleepScreen("reading"); });
    sleepRefreshBusyTimeout.setSingleShot(true);
    sleepRefreshBusyTimeout.setInterval(20000);
    connect(&sleepRefreshBusyTimeout, &QTimer::timeout, this, [this] {
        if (sleepRefreshHolds) {
            qWarning("kobalt-pb: refresh keep-awake released by timeout (%d holds)", sleepRefreshHolds);
            sleepRefreshHolds = 0;
            updateKeepAwake();
        }
    });
    // Diagnostics: a synced line every 30 s of awake time, to tell a hung task from a lost log tail.
    heartbeat.setInterval(30000);
    connect(&heartbeat, &QTimer::timeout, this, &Host::logHeartbeat);
    heartbeat.start();
    syncPoll.setInterval(200);
    connect(&syncPoll, &QTimer::timeout, this, [this] {
        auto *reader = controller.window();
        const bool pending = reader && !quitting && reader->pendingNetworkSync();
        // The reader bounds the upload: 2 s over a connection that is up, 12 s when it has to turn
        // Wi-Fi on first (2-4 s with a known network in range, a scan giving up within ~10 s).
        // pendingNetworkSync() ends with that budget; this is only the backstop.
        if (pending && syncClock.elapsed() < 13000)
            return;
        syncPoll.stop();
        qInfo("kobalt-pb: standby sync %s after %lld ms", pending ? "still pending, releasing" : "done",
              static_cast<long long>(syncClock.elapsed()));
        syncBusy = false;
        updateKeepAwake();
    });
}

Host::~Host() {
    qApp->removeEventFilter(this);
    if (current == this)
        current = nullptr;
}

void Host::start() {
    if (started)
        return;
    started = true;
    // A power-off (timed, or by hand from the lock screen) while Kobalt had the light off for
    // the standby: the firmware keeps the light off across it. Normally switched back on at
    // launch already (main); this catches a record that launch could not act on.
    restoreStandbyLight("start");
    // The page to show is chosen before the window is shown: the first frame is the boot
    // capture (or the opening view), never the empty host while the capture is read.
    if (!startPath.isEmpty())
        open(startPath);
    else
        showMessage(startMessage);
    showFullScreen();
}

void Host::open(const QString &path) {
    const QFileInfo file(path);
    if (!file.isFile() || !file.isReadable()) {
        showMessage(tr("Cannot read %1").arg(path) + "\n\n" + tr("Tap or press a key to leave."));
        return;
    }
    bookPath = file.absoluteFilePath();
    // Resumed after a power-off (the firmware reopens the book at boot, or the user does): the
    // page the boot logo shows, instead of the opening view, until the live page replaces it,
    // so the boot reads as one continuous page. The capture comes back as logical content and
    // the screen is already turned the way the device is held (the constructor read the gravity
    // sensor), so a page captured upside down and resumed upright reads right, and vice versa.
    // A book that was closed on purpose has no capture any more (markCurrentBook) and gets
    // Kobalt's opening view as usual; a different book never matches the capture's path, and a
    // capture taken in this same boot (no power-off since) is not used either. Nor is one at an
    // open long after the boot: the capture stands in for the page the boot screen just showed,
    // which is the firmware's relaunch of the book (about 15 s in) or an open from the home
    // screen right after; a book opened later in the day (after a PC session, say) starts with
    // the opening view, whatever ended the session before.
    static const int captureWindowSeconds = 180;
    const double uptime = uptimeSeconds();
    QImage saved;
    if (uptime >= 0 && uptime <= captureWindowSeconds) {
        saved = savedBootLogo(bookPath);
    } else {
        forgetBootLogo();
        qInfo("kobalt-pb: boot capture not used: opened %.0f s after the boot", uptime);
    }
    if (!saved.isNull() && saved.size() == size()) {
        bootPage->setPage(saved);
        setCurrentWidget(bootPage);
        qInfo("kobalt-pb: showing the boot logo's page with the loading bar while the book loads (uptime %.0f s)",
              uptimeSeconds());
    } else {
        setCurrentWidget(openingPage);
    }
    openingBusy = true;
    updateKeepAwake();
    controller.open(bookPath, size());
}

double Host::uptimeSeconds() {
    QFile file(QStringLiteral("/proc/uptime"));
    if (!file.open(QIODevice::ReadOnly))
        return -1;
    bool ok = false;
    const double seconds = QString::fromLatin1(file.readLine()).section(' ', 0, 0).toDouble(&ok);
    return ok ? seconds : -1;
}

QImage Host::capturePanel() {
    auto *native = QGuiApplication::platformNativeInterface();
    if (auto fn = native ? native->platformFunction("pbinkPanelImage") : nullptr)
        return reinterpret_cast<QImage (*)()>(fn)();
    return {};
}

void Host::updateBookPrivacy() {
    auto *reader = controller.window();
    if (!reader)
        return;
    const bool hidden = reader->hidesBookOnSleepScreen();
    if (hidden == bookPrivate)
        return;
    bookPrivate = hidden;
    // The boot logo follows at once: a page captured before the book was hidden must not stay.
    bootLogoForBook = false;
    qInfo("kobalt-pb: book %s the sleep, power-off and boot screens", hidden ? "hidden from" : "shown on");
}

// What stands for the book where the firmware shows its cover: a blank sheet for a hidden book.
QImage Host::firmwareCover() const {
    if (!bookPrivate)
        return bookCover;
    QImage blank(QGuiApplication::primaryScreen()->size(), QImage::Format_RGB32);
    blank.fill(Qt::white);
    return blank;
}

// The panel as shown, for the boot logo; blank for a hidden book (the reopen after a power-off
// then goes blank sheet -> live page).
QImage Host::bootCapture() const {
    QImage panel = capturePanel();
    if (bookPrivate && !panel.isNull()) {
        panel = QImage(panel.size(), QImage::Format_RGB32);
        panel.fill(Qt::white);
    }
    return panel;
}

// Kobalt's own sleep sequence, run while the device is already behind the lock screen (or at
// open, invisibly): it saves progress and composes the sleep image, which the presentation
// writes as the firmware's lock bitmap for the next standby.
void Host::taskBackground() {
    // A standby or a USB plug (PC Link takes the storage away): an update job ends where it is.
    if (updates)
        updates->suspend();
    if (powerOffWakeHold) {
        // The timed power-off's own background event: the task never woke, the images written
        // at the standby stand, and the firmware shows the power-off logo next. The light stays
        // off, and so the firmware saves it (it saves what its monitor last applied; a write
        // into the shared light state without the message was not saved): the next launch
        // switches it on (main).
        powerOffWakeHold = false;
        powerOffWakeFallback.stop();
        updateKeepAwake();
        qInfo("kobalt-pb: timed power-off follows the wake, as expected");
        return;
    }
    auto *reader = controller.window();
    if (!reader || quitting || asleep || currentWidget() != reader)
        return;
    asleep = true;
    // The engine's idle work waits for the wake (the reader parks the engine below).
    releaseIdleWork("standby");
    idleWorkSeen.invalidate();
    // From here to the wake no reload request reaches the task manager, and the log says how
    // close the last one came and what the firmware's state is.
    lockReloadsStandby(true);
    standbyBeganMs = QDateTime::currentMSecsSinceEpoch();
    standbyAwake.start();
    notSuspendedReported = false;
    lightAtStandby = lightAwake;
    qInfo("kobalt-pb: standby: last page turn %lld ms ago, %s; %s",
          lastPageTurn.isValid() ? static_cast<long long>(lastPageTurn.elapsed()) : -1LL,
          lockReloadStatus().constData(), firmwareState().constData());
    // A USB cable to a PC arrives as this same event (the firmware's PC Link / Charge prompt
    // takes the foreground); PC Link then takes the storage away and ends the app without a
    // close. Such a session is not resumed from the boot capture: the next open gets the
    // opening view. Told apart from a standby on the charger by the connection being new.
    const bool usbPlug = IsUSBconnected() > 0 && !usbAtLastInput;
    // The page as it was shown, before the sleep view is painted over it: the boot logo.
    updateBookPrivacy();
    const QImage page = usbPlug ? QImage() : bootCapture();
    if (sleepRefreshTimer.isActive()) {
        sleepRefreshTimer.stop();
        releaseAwakeForRefresh();
    }
    if (lockImageReloadInFlight())
        qWarning("kobalt-pb: standby while a lock image reload is in flight (half-asleep risk): %s",
                 lockReloadStatus().constData());
    // sleepReader() composes the sleep image only while the reader reports itself ready, which
    // includes updatesEnabled(); disable painting only afterwards, before the hide.
    reader->sleepReader();
    setUpdatesEnabled(false);
    reader->sleepViewReady();
    // KOsync's final upload runs after the sleep view (the reader bounds it, see syncPoll); a suspended
    // CPU would lose it, so stay awake until the reader reports it done.
    if (reader->pendingNetworkSync()) {
        syncBusy = true;
        updateKeepAwake();
        syncClock.start();
        syncPoll.start();
    }
    // A power-off usually follows a standby (long press on the lock screen): write the power-off
    // image for the sleep screen just presented (its page or cover under the "Powered off"
    // status, so the two screens tell apart as on Kobo), not an older one, and the boot logo
    // with it. The reader reuses its sleep image for it, so this is a tile paint and a write.
    // With the built-in sleep screen the power-off file holds the plain cover (applyStockSleepScreen),
    // as the firmware's reader leaves it; the boot capture is kept in every mode, so a power-off
    // with the book open boots into the page whatever the sleep screen.
    if (usbPlug) {
        // PC Link ends the app under the firmware's prompt, without a close: from here on the
        // book is open in Kobalt no longer, so a standby or power-off from the home screen is
        // the firmware's, with its own screens (as at a close). Files only: the firmware's
        // prompt is up and must not be disturbed (see leaveFirmwareScreens). Should the prompt
        // end in Charge instead, Kobalt is woken with the book still open and writes its sleep
        // image again (finishWake). The writes land before the sync below.
        leaveFirmwareScreens(firmwareCover(), "USB", true);
        firmwareScreensLeft = true;
        qInfo("kobalt-pb: USB connected: firmware screens restored, boot capture forgotten");
    } else {
        if (sleepMode() != sleep::Mode::Stock || bookPrivate)
            writePowerOffImage(reader->composePowerOffImage());
        updateBootLogo(page, "standby");
    }
    // Highlights into the firmware's Notes while the lock screen is up. Their pages come from
    // the engine first (a few milliseconds, a second and a half at most), so the device stays
    // awake until the mirror has run, and what it wrote is flushed like the rest below.
    notesBusy = true;
    updateKeepAwake();
    collectNotePages([this, usbPlug] {
        bool wrote = false;
        {
            mainthread::AllowBlocking allow("standby");
            wrote = mirrorHighlights(profileDirectory, usbPlug ? "USB" : "standby", bookPath, notePages);
        }
        if (wrote)
            ::sync();
        notesBusy = false;
        updateKeepAwake();
    });
    // EVT_BACKGROUND precedes every standby and every USB export. The firmware's PC Link export
    // was seen to drop what the apps had written since the last sync(2) (a standby's suspend
    // syncs, fdatasync alone did not survive), so flush everything now; ~0.1-0.3 s.
    ::sync();
    // The firmware lights the panel again at every resume, including the one its timed
    // power-off causes from standby, which lit the screen for a few seconds on the way to off.
    // The lock itself switches the light off before this runs (seen: the flag reads off here),
    // so this is usually nothing; when it is not, a wake by a press switches the light on again
    // (finishWake) and the power-off wake leaves it off (quietForeground). Not for a PC plug,
    // which ends the app under the firmware's prompt.
    standbyLightOff = !usbPlug && darkenForStandby() >= 0;
    // When the timed power-off is due, taken now: by the wake it causes the firmware's figure
    // may be minutes off (quietForeground).
    powerOffDueAt = timedPowerOffMoment();
    const int due = secondsToMoment(powerOffDueAt);
    const QByteArray timed = due == INT_MIN ? QByteArray()
                                            : ", timed power-off in " + QByteArray::number(due) + " s";
    qInfo("kobalt-pb: sleep sequence done (standby)%s%s", standbyLightOff ? ", frontlight off" : "",
          timed.constData());
}

// Asked by the platform plugin at EVT_FOREGROUND, before it repaints the panel: a wake that
// the firmware's timed power-off caused (its timer is due) is not shown at all. The timer then
// fires in this process within about 1.5 s and the firmware takes over; should it not (a press
// in the last seconds before it was due), the fallback timer or the press itself wakes the task.
int Host::quietForeground() {
    Host *self = current;
    if (!self || quitting || !self->asleep || self->powerOffWakeHold)
        return 0;
    const int due = secondsToTimedPowerOff();
    // The firmware's figure alone missed power-off wakes: with the one-hour timeout it read 610
    // to 615 s at the wake the timer caused (the shared last activity had moved some ten minutes
    // into the standby, the armed timer had not), so the wake was shown as a press, light and
    // all, two seconds before the power-off. The moment taken at the standby decides as well;
    // the timer was seen to fire from 6 s before it to 4 s after. A press that falls in the
    // window is held like the power-off's wake, and wakes by its own input or the fallback.
    const int reckoned = secondsToMoment(self->powerOffDueAt);
    const bool byFirmware = due != INT_MIN && due <= 15;
    const bool byStandby = due != INT_MIN && reckoned != INT_MIN && reckoned <= 15 && reckoned >= -60;
    self->powerOffWakeExpected = byFirmware || byStandby;
    const QByteArray standby = reckoned == INT_MIN
        ? QByteArray()
        : " (" + QByteArray::number(reckoned) + " s by the standby's reckoning)";
    if (due != INT_MIN)
        qInfo("kobalt-pb: wake with the timed power-off due in %d s%s%s", due, standby.constData(),
              self->powerOffWakeExpected ? ": staying asleep" : "");
    return self->powerOffWakeExpected ? 1 : 0;
}

void Host::taskForeground() {
    if (!asleep)
        return;
    if (powerOffWakeExpected) {
        powerOffWakeExpected = false;
        powerOffWakeHold = true;
        updateKeepAwake();
        powerOffWakeFallback.start();
        // The firmware lights the panel at the resume (seen: on at the level it had before the
        // standby, which the lock itself had switched off): off again, and recorded, since the
        // firmware keeps this off state across the power-off and the next start restores it.
        qInfo("kobalt-pb: power-off wake: frontlight %s at %d, kept dark", frontlightEnabled() ? "on" : "off",
              frontlightLevel());
        if (darkenForStandby() >= 0)
            standbyLightOff = true;
        return;
    }
    finishWake("press");
}

void Host::finishWake(const char *how) {
    const bool held = powerOffWakeHold;
    powerOffWakeHold = false;
    powerOffWakeFallback.stop();
    asleep = false;
    lockReloadsStandby(false);
    powerOffDueAt = LONG_MIN;
    if (standbyLightOff) {
        standbyLightOff = false;
        restoreStandbyLight(how);
    }
    qInfo("kobalt-pb: wake (%s) after %lld s, awake for %lld s of them; %s", how,
          static_cast<long long>((QDateTime::currentMSecsSinceEpoch() - standbyBeganMs) / 1000),
          static_cast<long long>(standbyAwake.isValid() ? standbyAwake.elapsed() / 1000 : -1),
          firmwareState().constData());
    // The firmware lights the panel again at the resume, before this runs. After a standby that
    // went wrong it did not (2026-11-29: awake behind the lock screen for five minutes, then a
    // wake with the light off): the light that was on before the standby is switched on again,
    // after a second look in case the firmware is only late.
    if (lightAtStandby.known && lightAtStandby.on && !frontlightEnabled()) {
        qInfo("kobalt-pb: frontlight off at the wake, on at %d before the standby: looking again in 1.5 s",
              lightAtStandby.level);
        lightCheckPending = true;
        holdAwakeForRefresh();
        const LightState before = lightAtStandby;
        QTimer::singleShot(1500, this, [this, before, how] {
            lightCheckPending = false;
            if (!asleep && !quitting) {
                if (!relight(before, how))
                    qInfo("kobalt-pb: frontlight on again by itself");
                noteLight();
            }
            releaseAwakeForRefresh();
        });
    }
    if (held) {
        // The plugin left the panel as the firmware had it: paint everything now.
        updateKeepAwake();
        auto *native = QGuiApplication::platformNativeInterface();
        if (auto fn = native ? native->platformFunction("pbinkFullRefresh") : nullptr)
            reinterpret_cast<void (*)()>(fn)();
    }
    ::sync(); // cheap here, and what is written before a plug must be on the flash (see taskBackground)
    auto *reader = controller.window();
    if (reader && !quitting) {
        reader->prepareWake();
        reader->wakeReader();
        reader->show();
    }
    setUpdatesEnabled(true);
    if (firmwareScreensLeft) {
        // The USB prompt ended in Charge: the book is still open here, so Kobalt's sleep image
        // goes back (the files were removed at the plug) before the next standby.
        firmwareScreensLeft = false;
        if (reader && !quitting) {
            qInfo("kobalt-pb: awake after the USB prompt with the book open: sleep image written again");
            scheduleSleepRefresh();
        }
    }
    // The image written at the standby is not reloaded here but at the refresh after the first
    // page turn (refreshSleepScreen), 0.3 s after it. Up to 0.11.1 it was reloaded "300 ms" after the
    // unlock, which the wake's reflow (about 1.2 s with the orientation restored) stretched to
    // 1.8 s: a cable plugged then (2026-11-14, 17:48) met the reload, and the firmware's PC Link
    // prompt ignored taps for 40 s. Until that turn, a lock shows the image of the last refresh
    // before the standby, the same page.
    if (lockReloadPending())
        qInfo("kobalt-pb: lock image reload left for the first page turn after the wake");
}

// The first lock image of the book, through the same burst-aware scheduler as a page turn: the
// composition and the bitmap write stay out of the way of pages turned right after the open
// (the engine is still rendering neighbours then, and a frame blitted under a late update tore).
// The open's own keep-awake hold is handed over to the scheduler's.
void Host::primeSleepScreen() {
    releaseAwakeForRefresh();
    scheduleSleepRefresh();
}

// Kobalt's sleep image for the current page, written as the lock bitmap and reloaded by the
// task manager while the device is awake, so that the next standby shows the page being read
// and not the one before it. Skipped when nothing changed (same progress, same battery).
// A page paint or a page-turn property change restarts the 1.2 s debounce; paints caused by the
// composition itself (page snapshot) are ignored.
// The refresh follows the page turn by 0.3 s, so that the bitmap write and the task manager's
// reload (together well under a second) are over while the hand is still on the page button:
// a lock that lands while taskmgr reloads leaves the device half asleep, and nothing the app can
// do refuses a lock (iv_sleepmode(0) does not). Quick successive turns coalesce into one refresh.
// Every page frame arrives here twice, a few ms apart: as the page's paint event (this host's
// filter sees it before the page paints) and as the reader_page_turn property the page sets
// while it paints. Up to 0.11.1 both counted as turns, so every turn looked like the second of a
// burst and the refresh ran 3 s after it, not 0.3 s (the log, beta.5 to beta.9: 614 of 660
// refreshes 2.5 s or more after the key). Only the property, when true, is a turn now; any
// other paint just restarts the countdown it finds.
// A turn within a second of the previous one waits 0.6 s instead, restarted by the next turn, so
// that quick turns (a held button repeats every 0.5 s) compose nothing in between. Up to 0.14.1
// that wait was 3 s, which put the reload 3.3 to 3.6 s after the last turn of a burst: of the
// 317 standbys in the log of 2026-10-29 to 11-29, none came within 1.75 s of a page turn but
// one, and 2 to 5 s after it is where they are densest, so the 3 s refresh ran just when a reader
// who has stopped turning reaches for the power button (2026-11-29: reload requested 224 ms
// before the lock, the device half asleep for five minutes). At 0.6 s the request goes out about
// a second after the last turn.
void Host::scheduleSleepRefresh(bool turn) {
    if (asleep || quitting || composingSleepImage || currentWidget() != controller.window())
        return;
    sleepRefreshRetries = 0;
    const bool active = sleepRefreshTimer.isActive();
    if (!active)
        holdAwakeForRefresh();
    if (!turn) {
        sleepRefreshTimer.start(active ? sleepRefreshTimer.interval() : 300);
        return;
    }
    // A turn within a second of the previous one is browsing: composing (tens of ms even with
    // the cached cover) would slow the next turn, so the refresh waits a little longer for the
    // next one, but not into the seconds in which a lock is likely.
    const bool burst = lastPageTurn.isValid() && lastPageTurn.elapsed() < 1000;
    lastPageTurn.start();
    sleepRefreshTurn = true;
    sleepRefreshTimer.start(burst ? 600 : 300);
    // A read of shared memory. A page was just turned, so the device is not locked.
    if (keyLocked())
        keyLockSeenWhileReading();
}

void Host::noteLight() {
    if (asleep || quitting || lightCheckPending || powerOffWakeHold)
        return;
    lightAwake = lightState();
}

QByteArray Host::firmwareState() {
    return QByteArray("key lock ") + (keyLocked() ? "set" : "clear") + ", foreground task " +
           QByteArray::number(foregroundTask()) + " (this task " + QByteArray::number(GetCurrentTask()) +
           ", task manager " + QByteArray::number(taskManagerTask()) + "), sleep mode " +
           QByteArray::number(GetSleepmode()) + ", frontlight " + (frontlightEnabled() ? "on" : "off") + " at " +
           QByteArray::number(frontlightLevel()) + ", charging " + QByteArray::number(IsCharging()) + ", usb " +
           QByteArray::number(IsUSBconnected());
}

// A synced line every 30 s of awake time, to tell a hung task from a lost log tail. A device in
// standby is suspended and counts none, so a standby normally leaves a few of these lines at
// most (the minute or two before the firmware suspends, a wake by the firmware's timers); one
// every 30 s by the clock is a device that is not suspending. The longest such run of an
// ordinary standby in the log of 2026-10-29 to 11-29 was nine lines; the two standbys that left
// the device half asleep ran on for 10 (until the wake) and 89.
void Host::logHeartbeat() {
    if (!asleep) {
        qInfo("kobalt-pb: alive");
        return;
    }
    const qint64 byClock = (QDateTime::currentMSecsSinceEpoch() - standbyBeganMs) / 1000;
    const qint64 awake = standbyAwake.elapsed() / 1000;
    qInfo("kobalt-pb: alive (asleep) for %lld s, awake for %lld s of them; %s", static_cast<long long>(byClock),
          static_cast<long long>(awake), firmwareState().constData());
    // Not on a cable: at the PC Link prompt and on the charger the device stays awake by itself.
    if (!notSuspendedReported && !powerOffWakeHold && awake >= 300 && byClock - awake < 15 &&
        IsUSBconnected() <= 0 && IsCharging() <= 0) {
        notSuspendedReported = true;
        qWarning("kobalt-pb: standby without a suspend for %lld s (half asleep): %s", static_cast<long long>(awake),
                 lockReloadStatus().constData());
    }
}

void Host::holdAwakeForRefresh() {
    ++sleepRefreshHolds;
    sleepRefreshBusyTimeout.start(); // safety net: never hold the device awake for long
    updateKeepAwake();
}

void Host::releaseAwakeForRefresh() {
    if (sleepRefreshHolds > 0)
        --sleepRefreshHolds;
    if (!sleepRefreshHolds)
        sleepRefreshBusyTimeout.stop();
    updateKeepAwake();
}

void Host::refreshSleepScreen(const char *reason) {
    auto *reader = controller.window();
    if (!reader || quitting || asleep || currentWidget() != reader) {
        releaseAwakeForRefresh();
        return;
    }
    updateBookPrivacy();
    noteLight();
    // The built-in sleep screen: the reader composes nothing for it (captureSleepScreen), and
    // the firmware's own picture is put back instead of Kobalt's last one staying on disk. A
    // hidden book gets Kobalt's private screen instead, as on Kobo: the power-off file would
    // otherwise hold its cover.
    if (sleepMode() == sleep::Mode::Stock && !bookPrivate) {
        applyStockSleepScreen();
        releaseAwakeForRefresh();
        return;
    }
    stockApplied = false;
    composingSleepImage = true;
    QElapsedTimer composeClock;
    composeClock.start();
    QImage powerOff;
    const QImage image = reader->composeSleepImage(&powerOff);
    composingSleepImage = false;
    if (composeClock.elapsed() > 30)
        qInfo("kobalt-pb: sleep image composed in %lld ms", static_cast<long long>(composeClock.elapsed()));
    if (image.isNull()) {
        // Not ready (a passage jump still renders its neighbours, a panel is open): try again.
        if (++sleepRefreshRetries <= 5) {
            qInfo("kobalt-pb: sleep image not ready (%s), retry %d", reason, sleepRefreshRetries);
            sleepRefreshTimer.start(2000);
        } else {
            releaseAwakeForRefresh();
        }
        return;
    }
    sleepRefreshRetries = 0;
    QPointer<Host> self(this);
    const QString why = QString::fromLatin1(reason);
    const bool queued = writeLockImagesAsync(image, powerOff, [self, why](bool ok) {
        if (!self || quitting)
            return;
        if (ok && !self->bootLogoForBook && !self->asleep) {
            self->bootLogoForBook = true;
            self->updateBootLogo(self->bootCapture(), "open");
        }
        if (!ok || self->asleep) {
            if (ok)
                markLockReloadPending();
            self->releaseAwakeForRefresh();
            return;
        }
        takeLockReloadPending(); // this reload covers the standby's write too
        requestLockImageReload(why.toLatin1().constData(), [self] {
            if (self)
                self->releaseAwakeForRefresh();
        });
    });
    const bool afterTurn = std::exchange(sleepRefreshTurn, false);
    if (queued)
        return;
    // Same image as the one already on disk: still to be reloaded if the standby wrote it, but
    // only after a turn (the hand on the page button), not for the wake's own repaints.
    if (afterTurn && takeLockReloadPending()) {
        requestLockImageReload("after the wake", [self] {
            if (self)
                self->releaseAwakeForRefresh();
        });
        return;
    }
    releaseAwakeForRefresh();
}

sleep::Mode Host::sleepMode() const {
    return sleep::mode(storage::readPreferences(preferencesPath).object);
}

// Once per choice of the built-in sleep screen: Kobalt's lock bitmaps go, taskmgr reloads (so
// the next standby shows the firmware's picture, not its cached copy of Kobalt's), and the
// power-off file gets the book's plain cover, which is what the firmware's own reader puts
// there: the firmware's Power-off logo setting then means the same with Kobalt as with its
// reader (the cover, or the firmware's default or the user's own pictures, which ignore the
// file). The boot capture is not the sleep screen's business: it is taken here after the open
// (the lock-image write, which triggers it in the other modes, does not happen) and at every
// standby, so a power-off with the book open boots into the page in this mode too.
void Host::applyStockSleepScreen() {
    if (stockApplied)
        return;
    stockApplied = true;
    if (!writeCoverAsPowerOffImage(bookCover))
        qInfo("kobalt-pb: built-in sleep screen: no cover for the power-off file");
    if (!bootLogoForBook) {
        bootLogoForBook = true;
        updateBootLogo(bootCapture(), "open");
    }
    if (!restoreFirmwareLockImages()) {
        qInfo("kobalt-pb: built-in sleep screen: no lock image of Kobalt's to remove");
        return;
    }
    holdAwakeForRefresh();
    QPointer<Host> self(this);
    requestLockImageReload("built-in sleep screen", [self] {
        if (self)
            self->releaseAwakeForRefresh();
    });
}

void Host::usbEvent(int type) {
    // Seen on the Era Lite: a USB plug reaches the app as EVT_BACKGROUND (the firmware's PC Link /
    // Charge prompt takes the foreground), so the standby sequence above saves progress; the
    // storage events below were never delivered to the task. Kept in case other firmware does.
    // 163 = USB storage connected: save now. 72 = file system about to go away (PC Link chosen).
    qInfo("kobalt-pb: usb event %d", type);
    if (type == 163) {
        if (auto *reader = controller.window())
            reader->checkpoint();
        ::sync(); // PC Link may take the storage away without a flush
    } else if (type == 72) {
        qInfo("kobalt-pb: storage leaving, closing");
        close();
    }
}

void Host::updateKeepAwake() {
    keepAwake(openingBusy || downloadBusy || syncBusy || bootLogoBusy || inputBusy || powerOffWakeHold ||
              notesBusy || updateBusy || idleWorkBusy || sleepRefreshHolds > 0);
}

// Every 250 ms of awake time while a book is open (a suspended device runs no timers, so this
// costs nothing while it sleeps). Upstream's Hybrid counts the pages of the whole book in idle
// time: after the third page turn of a session, or at once for a book that is in the parsed-book
// cache, once 2 s have passed without work for the engine (buildQuietMilliseconds). A Kobo is
// awake then. This device suspends 2 s after the last key release, which is when that wait
// ends: the count started late or not at all and went on only in the awake moments around the
// next turns (the log of 2026-12-01: the whole book ready 189 s after the third turn, 9 s of
// them awake; 4 to 8 s of work for books of 450 to 900 pages).
// Awake, then, while the engine is in a job (the count runs inside one, on its own thread; so
// do the preparation of the turn that shows the whole book, the parsed-book cache written in
// steps after that turn, and the last of it at a close), and for the quiet wait plus a second
// after the engine's last job while the reader still has pages to count. Between two jobs of
// one piece of work the engine is idle for a moment: 600 ms cover that. Not during a standby:
// the reader parks the engine there and the count goes on at the wake.
void Host::pollIdleWork() {
    auto *reader = controller.window();
    if (!reader || asleep) {
        releaseIdleWork("standby");
        return;
    }
    if (!engineActivity().quiescent())
        idleWorkSeen.start();
    if (!idleWorkSeen.isValid())
        return;
    const bool counting = !quitting && currentWidget() == reader && reader->paginationPending();
    const qint64 linger = counting ? renderingMode::buildQuietMilliseconds() + 1000 : 600;
    if (idleWorkSeen.elapsed() >= linger) {
        releaseIdleWork(counting ? "nothing left that runs without a page turn" : "done");
        idleWorkSeen.invalidate();
        return;
    }
    if (idleWorkBusy) {
        if (idleWorkHeld.elapsed() >= idleWorkLimit) {
            // A count that long is a very large book, or a job that does not end. Either way
            // the battery comes first: the count goes on in the awake moments, as it did.
            idleWorkSpent = true;
            releaseIdleWork("limit");
        }
        return;
    }
    if (idleWorkSpent)
        return;
    idleWorkBusy = true;
    idleWorkHeld.start();
    updateKeepAwake();
}

void Host::releaseIdleWork(const char *why) {
    if (!idleWorkBusy)
        return;
    idleWorkBusy = false;
    updateKeepAwake();
    // Every page turn holds for the moment its page and the pages beside it take: only a hold
    // that outlasted the 2 s after a touch or key is worth a line.
    const qint64 held = idleWorkHeld.elapsed();
    if (held >= idleWorkLimit)
        qWarning("kobalt-pb: idle engine work: still busy after %lld s awake, the device may sleep again",
                 static_cast<long long>(held / 1000));
    else if (held > 2500)
        qInfo("kobalt-pb: idle engine work: awake for %lld ms (%s)", static_cast<long long>(held), why);
}

// Asks the reader's engine for the page of each highlight of the open book and keeps the answers
// (notePages); `then` runs once they are in, or after a second and a half without them (a layout
// in progress, a reader on its way out), or at once when there is nothing to ask.
void Host::collectNotePages(std::function<void()> then) {
    auto *reader = controller.window();
    QStringList positions;
    if (reader && !bookPath.isEmpty()) {
        mainthread::AllowBlocking allow("annotation pages at standby or close");
        positions = highlightPositions(profileDirectory, bookPath);
    }
    if (positions.isEmpty()) {
        if (then)
            then();
        return;
    }
    notePagesAsked.start();
    auto pending = std::make_shared<bool>(true);
    QPointer<Host> self(this);
    auto finish = [pending, then] {
        if (std::exchange(*pending, false) && then)
            then();
    };
    reader->positionPages(positions, [self, positions, finish](QVector<int> pages) {
        if (!self)
            return;
        if (pages.size() == positions.size())
            for (int i = 0; i < pages.size(); ++i)
                if (pages[i] >= 0)
                    self->notePages.insert(positions[i], pages[i]);
        finish();
    });
    if (then)
        QTimer::singleShot(1500, this, finish);
}

void Host::updateBootLogo(const QImage &panel, const char *reason) {
    if (quitting || bootLogoWriteInFlight())
        return;
    QPointer<Host> self(this);
    const bool started = writeBootLogo(panel, bookPath, reason, [self] {
        if (!self)
            return;
        self->bootLogoBusy = false;
        self->updateKeepAwake();
    });
    if (started) {
        bootLogoBusy = true;
        updateKeepAwake();
    }
}

bool Host::connectNetwork(bool interactive) {
    auto *native = QGuiApplication::platformNativeInterface();
    if (auto fn = native ? native->platformFunction("pbinkConnectNetwork") : nullptr)
        return reinterpret_cast<int (*)(int)>(fn)(interactive ? 1 : 0) == 1;
    return false;
}

void Host::keepAwake(bool keep) {
    auto *native = QGuiApplication::platformNativeInterface();
    if (auto fn = native ? native->platformFunction("pbinkSetKeepAwake") : nullptr)
        reinterpret_cast<void (*)(int)>(fn)(keep ? 1 : 0);
}

void Host::followScreen() {
    const QRect screen = QGuiApplication::primaryScreen()->geometry();
    setGeometry(screen);
    if (auto *reader = controller.window())
        reader->resize(screen.size());
    qInfo("kobalt-pb: screen now %dx%d", screen.width(), screen.height());
}

Qt::ScreenOrientation Host::fromInkviewOrientation(int value) {
    switch (value) {
    case 3: return Qt::InvertedPortraitOrientation;
    case 2: return Qt::LandscapeOrientation;
    case 1: return Qt::InvertedLandscapeOrientation;
    default: return Qt::PortraitOrientation;
    }
}

Qt::ScreenOrientation Host::startOrientation(int inkviewOrientation) const {
    const Qt::ScreenOrientation held = fromInkviewOrientation(inkviewOrientation);
    const QJsonObject settings = storage::readPreferences(preferencesPath).object;
    if (settings.value("auto_rotate").toBool(false))
        return held;
    const int saved = settings.value("orientation").toInt(Qt::PortraitOrientation);
    const Qt::ScreenOrientation axis =
        saved == Qt::LandscapeOrientation || saved == Qt::InvertedLandscapeOrientation ? Qt::LandscapeOrientation
                                                                                        : Qt::PortraitOrientation;
    const bool onAxis = axis == Qt::PortraitOrientation
                            ? (held == Qt::PortraitOrientation || held == Qt::InvertedPortraitOrientation)
                            : (held == Qt::LandscapeOrientation || held == Qt::InvertedLandscapeOrientation);
    return onAxis ? held : axis;
}

void Host::deviceTurned(int inkviewOrientation) {
    if (controller.window())
        return;
    // Like Kobalt: settle for 250 ms, transient readings while turning must not flip the screen.
    pendingTurn = inkviewOrientation;
    if (!turnTimer.isActive()) {
        turnTimer.setSingleShot(true);
        connect(&turnTimer, &QTimer::timeout, this, [this] {
            if (!controller.window() && pendingTurn >= 0)
                rotateScreen(startOrientation(pendingTurn));
        }, Qt::UniqueConnection);
    }
    turnTimer.start(250);
}

void Host::rotateScreen(Qt::ScreenOrientation orientation) {
    if (quitting) {
        qInfo("kobalt-pb: ignoring rotation to %d while quitting", int(orientation));
        return;
    }
    qInfo("kobalt-pb: rotate to Qt orientation %d", int(orientation));
    auto *native = QGuiApplication::platformNativeInterface();
    if (auto fn = native ? native->platformFunction("pbinkSetOrientation") : nullptr) {
        const auto sideways = [](Qt::ScreenOrientation value) {
            return value == Qt::LandscapeOrientation || value == Qt::InvertedLandscapeOrientation;
        };
        const auto before = QGuiApplication::primaryScreen()->orientation();
        reinterpret_cast<void (*)(int)>(fn)(int(orientation));
        // A half turn keeps the layout: the plugin's full refresh already drew the final page, and
        // no reflow follows, so waiting for one flashed the next page turn instead.
        if (before == orientation || sideways(before) != sideways(orientation))
            rotationClock.start();
    } else {
        qWarning("kobalt-pb: no rotation support in the platform plugin");
    }
}

// Kobo's panel flashes by itself when the screen turns; this one does not, and the reflowed
// page would be drawn over the "updating page layout" notice with a partial update. The page
// repaints under the notice while the engine is busy (seen 1 s after a turn), so time is no
// guide: the first page paint for which the reader reports itself ready (reflow done, page image
// at the new viewport size) is the reflowed page, and that frame gets the full flash. Forgotten
// after a minute, in case no such paint comes (menu opened, book closed).
// The same for the page under a closed KOsync dialog (the opening notice, the position choice,
// the manual-sync prompt): Kobalt hides them without a flash request and the page came back with
// a partial update, keeping the card's ghost. For "Use remote" the first ready paint is the
// destination page, after the jump. Forgotten after 10 s.
void Host::flashAfterTurn() {
    if (rotationClock.isValid() && rotationClock.elapsed() >= 60000)
        rotationClock.invalidate();
    if (dialogClock.isValid() && dialogClock.elapsed() >= 10000)
        dialogClock.invalidate();
    if (settingsClock.isValid() && settingsClock.elapsed() >= 10000)
        settingsClock.invalidate();
    if (!rotationClock.isValid() && !dialogClock.isValid() && !settingsClock.isValid())
        return;
    auto *reader = controller.window();
    if (!reader || !reader->readyForPresentation())
        return;
    if (settingsClock.isValid()) {
        // Settings left for the menu (Light, Stats): the page is still under the bars, and
        // closing the menu flashes on its own.
        const auto *bars = reader->findChild<QWidget *>("readingMenuControlsTop");
        if (bars && bars->isVisible()) {
            settingsClock.invalidate();
            if (!rotationClock.isValid() && !dialogClock.isValid())
                return;
        }
    }
    if (settingsClock.isValid())
        qInfo("kobalt-pb: full flash for the page under the closed Settings, %lld ms after it hid",
              static_cast<long long>(settingsClock.elapsed()));
    if (rotationClock.isValid())
        qInfo("kobalt-pb: full flash for the reflowed page, %lld ms after the turn",
              static_cast<long long>(rotationClock.elapsed()));
    if (dialogClock.isValid())
        qInfo("kobalt-pb: full flash for the page under the closed KOsync dialog, %lld ms after it hid",
              static_cast<long long>(dialogClock.elapsed()));
    rotationClock.invalidate();
    dialogClock.invalidate();
    settingsClock.invalidate();
    platform::flashNextFrame();
}

// The reader opens its menu from a tap in the centre zone of the page (its tap zones decide);
// the PocketBook's power/menu buttons get the same treatment.
void Host::openReaderMenu() {
    auto *reader = controller.window();
    if (!reader || currentWidget() != reader || QApplication::activeModalWidget())
        return;
    auto *page = static_cast<ReadingPage *>(reader->findChild<QWidget *>("readingPage"));
    if (page && page->isVisible() && page->tapped)
        page->tapped(page->rect().center());
}

void Host::showMessage(const QString &text) {
    message->setText(text);
    setCurrentWidget(message);
}

void Host::closeEvent(QCloseEvent *event) {
    if (controller.idle()) {
        event->accept();
        return;
    }
    event->ignore();
    if (closing)
        return;
    closing = true;
    controller.close();
}

bool Host::eventFilter(QObject *object, QEvent *event) {
    // The reader is told to close: it saves and gives its engine up within a second. The pages
    // of its highlights are asked for now, for the mirror that runs once the book is closed (a
    // highlight made just before leaving would otherwise be listed on page 1).
    if (event->type() == QEvent::Close && !quitting && object == controller.window())
        updateBookPrivacy();
    if (event->type() == QEvent::Close && !quitting && object == controller.window() &&
        (!notePagesAsked.isValid() || notePagesAsked.elapsed() > 3000))
        collectNotePages({});
    // Kobalt's dictionaries page downloads from GitHub: bring Wi-Fi up as it opens (the firmware
    // keeps Wi-Fi off until something asks for it).
    if (event->type() == QEvent::Show && object->objectName() == "dictionaries")
        QTimer::singleShot(0, this, [] { ensureNetwork(); });
    // A KOsync dialog closing (the opening notice with the sync result, the position choice, the
    // manual-sync prompt): the next page paint with the reader ready gets a full flash
    // (flashAfterTurn), the card would otherwise leave its ghost under the page.
    if (event->type() == QEvent::Hide) {
        const auto name = object->objectName();
        if (name == "kosyncOpening" || name == "kosyncChoice" || name == "kosyncManualPrompt")
            dialogClock.start();
        // Settings closing (its close button, the toolbar's Settings button, a tap on the page):
        // the same, once the page is back without the menu (flashAfterTurn).
        if (name == "settingsPanel" && object->isWidgetType() && controller.window() &&
            controller.window()->isAncestorOf(static_cast<QWidget *>(object)))
            settingsClock.start();
    }
    // Kobalt's full-refresh request (as the Kobo flush hook and the Android canvas consume it).
    if (event->type() == QEvent::DynamicPropertyChange) {
        auto *change = static_cast<QDynamicPropertyChangeEvent *>(event);
        if (change->propertyName() == "reader_full_flash" && object->property("reader_full_flash").toBool()) {
            object->setProperty("reader_full_flash", false);
            // Kobalt's own flash (closing the menu with a tap) also clears Settings.
            settingsClock.invalidate();
            platform::flashNextFrame();
        } else if (change->propertyName() == "reader_animation_direction") {
            const int direction = object->property("reader_animation_direction").toInt();
            if (direction) {
                object->setProperty("reader_animation_direction", 0);
                platform::animateNextFrame(direction);
            }
        } else if (change->propertyName() == "reader_page_turn") {
            // Consumed, as the Kobo refresh hook does, so that the next turn changes it again.
            const bool turn = object->property("reader_page_turn").toBool();
            if (turn)
                object->setProperty("reader_page_turn", false);
            scheduleSleepRefresh(turn);
        } else if (change->propertyName() == "reader_exit_clean_pending" &&
                   object->property("reader_exit_clean_pending").toBool()) {
            // Kobalt is closing the book on its own: the restore of the start orientation follows,
            // nothing of this host may be painted any more.
            quitting = true;
            setUpdatesEnabled(false);
        }
        return false;
    }
    if (powerOffWakeHold && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::KeyPress))
        finishWake("input"); // a press after all, not the timed power-off
    if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease) {
        if (event->type() == QEvent::MouseButtonPress) {
            usbAtLastInput = usbConnectedAtInput();
            idleWorkSpent = false;
            inputSettle.stop();
            if (!inputBusy) {
                inputBusy = true;
                updateKeepAwake();
            }
        } else {
            inputSettle.start();
            // After the release has been handled: the light panel and the edge swipe set the light.
            QTimer::singleShot(0, this, &Host::noteLight);
        }
    }
    if (event->type() == QEvent::Paint && object->objectName() == "readingPage") {
        flashAfterTurn();
        scheduleSleepRefresh();
    }
    if (currentWidget() == message &&
        (event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::KeyPress)) {
        close();
        return true;
    }
    if (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease) {
        auto *key = static_cast<QKeyEvent *>(event);
        if (event->type() == QEvent::KeyPress) {
            usbAtLastInput = usbConnectedAtInput();
            if (!key->isAutoRepeat())
                idleWorkSpent = false;
        }
        if (key->key() == Qt::Key_Home || key->key() == Qt::Key_Back) {
            if (event->type() == QEvent::KeyPress)
                close();
            return true;
        }
        if (key->key() == Qt::Key_PowerOff || key->key() == Qt::Key_Menu) {
            if (event->type() == QEvent::KeyPress && !key->isAutoRepeat())
                openReaderMenu();
            return true;
        }
        // The reader only handles page keys itself while it is the active modal widget (as on
        // Kobo); here it is a child of this host, so forward the physical page buttons, with the
        // key, so the user's button mapping (Settings → Controls → Hardware buttons) applies.
        auto *reader = controller.window();
        if (reader && currentWidget() == reader && reader->isEnabled() && !QApplication::activeModalWidget() &&
            !qobject_cast<QLineEdit *>(QApplication::focusWidget()) && !(updates && updates->dialogVisible())) {
            const int direction = readerServices().pageButtonDirection(key);
            if (direction) {
                if (event->type() == QEvent::KeyPress) {
                    // A held button keeps turning, as in the firmware's reader and KOReader:
                    // inkview repeats the key while it is down (EVT_KEYREPEAT, Qt auto-repeat
                    // here). One turn per repeat, once the previous page is on screen and no
                    // sooner than the plugin's frame pacing, so turns do not pile up.
                    if (!key->isAutoRepeat()) {
                        reader->physicalPageButton(key->key(), direction);
                        heldTurnClock.start();
                    } else if (reader->readyForPresentation() && heldTurnClock.isValid() &&
                               heldTurnClock.elapsed() >= 350) {
                        reader->physicalPageButton(key->key(), direction);
                        heldTurnClock.start();
                    }
                }
                return true;
            }
        }
    }
    return false;
}
}
