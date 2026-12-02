// Pumps inkview's event loop from Qt's and turns inkview events into Qt input events.
#pragma once
#include <QObject>
#include <QTimer>
#include <QPoint>
#include <QVector>
#include <QProcess>
#include <QElapsedTimer>

class PbInkScreen;

class PbInkEvents : public QObject
{
    Q_OBJECT
public:
    explicit PbInkEvents(PbInkScreen *screen, bool debug, QObject *parent = nullptr);
    ~PbInkEvents() override;
    void start();
    // Last gravity code delivered by inkview, or -1 before the first event.
    int lastOrientation() const { return mLastOrientation; }
    // Silent connection to a known network in the background, in two steps that never block
    // the GUI thread and never open the firmware's network chooser: the firmware's scan process
    // (WiFiScanProcessStart, polled) to see whether one of the configured networks
    // (EnumWirelessNetworks) is in range, and only then the firmware's agent
    // (/ebrmain/bin/netagent connect) as a child process. Both NetConnectAsync and a bare agent
    // connect open the chooser over the task when nothing known answers, and each cancel
    // reached the host as a background/foreground pair that looked like a wake, which asked
    // again. NetConnectSilent does not open it but blocks the GUI thread for the firmware's 28 s
    // search when the network is absent (seen after a power cut). `done(connected, context)`
    // runs on the GUI thread once: no known network in range, the agent exited, the link is up,
    // or the safety limit passed. Several callers share one attempt.
    typedef void (*NetworkDone)(int connected, void *context);
    void connectNetworkAsync(NetworkDone done, void *context);
    // Asked at every EVT_FOREGROUND before the panel is repainted; a nonzero answer keeps the
    // panel as the firmware left it (the host keeps the task asleep through a wake the
    // firmware's timed power-off caused, see Host::quietForeground). taskShown() is emitted
    // either way.
    typedef int (*ForegroundFilter)();
    void setForegroundFilter(ForegroundFilter filter) { mForegroundFilter = filter; }

    // inkview's sleep mode, from the host's keep-awake wish and the plugin's own (a page key it
    // is holding back, see holdKey): awake while either asks for it.
    static void setHostKeepAwake(bool keep);

signals:
    // inkview gravity sensor code: 0 upright, 2 clockwise, 3 upside down, 1 counter-clockwise.
    void deviceOrientation(int value);
    // inkview made the task visible (EVT_SHOW); the firmware applied its orientation just before.
    void taskShown();
    // EVT_BACKGROUND: the task went behind the firmware (standby lock screen, another task).
    void taskBackground();
    // USB: EVT_USBSTORE_IN (163) / EVT_USBSTORE_OUT (164), EVT_FSINCOMING (72) / EVT_FSCHANGED (73).
    void usbEvent(int type);

private:
    static int handlerStatic(int type, int par1, int par2);
    int handle(int type, int par1, int par2);
    void pump();
    static int mapKey(int ivKey);
    void sendKey(int type, int ivKey);

    // The key events of the last seconds, written to the log at every background event: what
    // reached the task right before a standby. On an InkPad 4 a page key arrived about half a
    // second before the standby a closing cover causes, and turned the page.
    struct KeyRecord
    {
        qint64 at;
        int type, key, count, keyLock;
    };

    static const int keyHistorySize = 12;
    KeyRecord mKeyHistory[keyHistorySize];
    int mKeyHistoryCount = 0;
    QElapsedTimer mClock;
    void noteKey(int type, int key, int count);
    void logKeysBeforeBackground();

    // The cover-key guard, on for the InkPad 4 and elsewhere with the file
    // applications/kobalt/cover-key-guard (see keyGuardEnabled). A page key pressed after a
    // pause is held back for a moment: when its release was already waiting behind it (the
    // button is not down any more as the press is delivered), it is kept until it is clear
    // that no standby follows, and not delivered when one does.
    enum class Held { None, Settling, Waiting };
    Held mHeld = Held::None;
    int mHeldKey = 0, mHeldPressType = 0, mHeldReleaseType = 0;
    bool mHeldReleased = false;
    int mLockedKey = 0; // a page key not delivered because the key lock was set, until its release
    QElapsedTimer mHeldClock, mLastForeground;
    QTimer mHeldTimer;
    int mKeyGuard = -1; // not looked up yet
    bool keyGuardEnabled();
    bool holdKey(int type, int ivKey, bool afterPause);
    void endHold(const char *why, bool deliver);
    static void applySleepMode();
    static bool sHostKeepAwake, sInputKeepAwake;

    void networkDone(int status, const char *how);
    void pollNetwork();
    bool knownNetworkInRange(bool *scanned);
    bool mConnecting = false, mScanning = false;
    QElapsedTimer mScanClock;
    QTimer mNetworkLimit, mNetworkPoll;
    QProcess *mNetAgent = nullptr;
    QVector<QPair<NetworkDone, void *>> mNetworkWaiters;

    PbInkScreen *mScreen;
    ForegroundFilter mForegroundFilter = nullptr;
    QTimer mTimer;
    int (*mQuickLoop)() = nullptr;
    QElapsedTimer mLastInput, mLastTurn, mFirmwareStep;
    bool mDebug;
    bool mDown = false;
    int mLastOrientation = -1;
    QPoint mLast;
    static PbInkEvents *sInstance;
};
