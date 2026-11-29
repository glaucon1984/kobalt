// Refresh hooks of the reader, mapped onto the pbink platform plugin: a "clean" page refresh
// becomes a full (flashing) e-ink update of the next frame; everything else stays with the
// plugin's per-frame partial update.
#include "platform/api/display_refresh.h"
#include <QGuiApplication>
#include <QWidget>
#include <qpa/qplatformnativeinterface.h>

namespace kobalt::platform {
namespace {
void flashNext() {
    auto *native = QGuiApplication::platformNativeInterface();
    if (!native)
        return;
    if (auto fn = native->platformFunction("pbinkFlashNext"))
        reinterpret_cast<void (*)()>(fn)();
}
}
// Kobalt asks for a flashing refresh by setting "reader_full_flash" on its window (page counts,
// chapter starts, menus); the host consumes that property and calls this.
void flashNextFrame() {
    flashNext();
}
// Kobalt sets "reader_animation_direction" on the reader's top-level window for a turn it wants
// animated; the host consumes it and the plugin sweeps the next frame in.
void animateNextFrame(int direction) {
    auto *native = QGuiApplication::platformNativeInterface();
    if (!native)
        return;
    if (auto fn = native->platformFunction("pbinkAnimateNext"))
        reinterpret_cast<void (*)(int)>(fn)(direction);
}
// Interface text, the cover replacing the opening placeholder and an ordinary page all stay with
// the plugin's per-frame partial update; only a clean page asks for the flash.
void requestRefresh(QWidget *widget, RefreshIntent intent) {
    if (!widget)
        return;
    if (intent == RefreshIntent::CleanPage) {
        flashNext();
        widget->update();
    }
}
void setReaderRefreshWindow(QWidget *) {}
}
// platform::configureLoopback comes from platforms/kobo/common/loopback.cpp (plain Linux ioctls).
