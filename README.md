<p align="center">
  <img src="assets/kobalt.svg" alt="Kobalt" width="320" height="208">
</p>

**Kobalt is an EPUB reader with a Qt reading interface. Its rendering engine is [Blaze](doc/engines.md), Kobalt’s fork of CREngine, which is optimized for low-power, single core ARM chips.**

> [!NOTE]
> This is a fork of [nicoverbruggen/kobalt](https://github.com/nicoverbruggen/kobalt) that adds a **PocketBook** version, on the `pocketbook` branch. Everything else is Nico Verbruggen's work; the Kobo, Android and macOS versions are his and are documented below unchanged. See [PocketBook](#pocketbook) and [Kobalt on PocketBook](doc/pocketbook.md).

The reader UI is its own thing, and it comes with a library organization option for platforms where integration with existing library features isn't possible. On Android, for example, it runs as a standalone app, and on Kobo it runs somewhat integrated into Kobo's own OS.

### Which platforms are currently supported?

- **Kobo** (the primary platform; Kobo OS 4.x and Kobo OS 6.x beta)
- **Android** (see also [building for Android](doc/building.md#android))
- **macOS and Linux** (for desktop development and testing)
- **PocketBook** (this fork's addition; see [Kobalt on PocketBook](doc/pocketbook.md))

### Desktop development

Follow the [macOS setup guide](doc/building.md#mac) or the [Linux setup guide](doc/building.md#linux). Once the prerequisites are installed, run `./start.sh` from the repository root and choose **Build and launch desktop**. The build guide also covers building and running tests from the terminal.

### PocketBook

The PocketBook version is this fork's addition: Kobalt's reader as a standalone app on PocketBook e-readers. It opens DRM-free EPUBs from the device's library (as the default reader, or through **Open with**), shares reading progress with the built-in reader, and brings Kobalt's dictionaries, KOsync, fonts, frontlight control and sleep screen to the device. It is developed and tested on a PocketBook Era Lite. [Kobalt on PocketBook](doc/pocketbook.md) has the installation steps; [Building](doc/building.md#pocketbook) the build; the [port notes](doc/pocketbook-notes.md) are the development log, written for the next person (or agent) who works on the port.

Kobalt was built for Kobo devices, and almost everything in the port exists because a PocketBook does the same things differently. What had to change, in plain words:

- **Building for a different kind of device.** PocketBooks run older system software than Kobalt expects, so the app and Qt were compiled with a toolchain that pairs a modern compiler with the PocketBook SDK's system libraries.
- **Drawing on the screen.** Kobalt talks to a Kobo's screen directly. On a PocketBook, apps draw through the firmware's display layer, so a Qt platform plugin was written that paints Kobalt's pages, menus and dialogs on the e-ink screen and delivers touches and keys.
- **Launching from the library.** The firmware only runs reader apps installed in a specific place and listed in its file-type settings; the installer handles that, plus the name and icon on the Apps screen.
- **Physical page buttons** did nothing at first. They are forwarded to the reader, swap sides when the device is upside down and keep turning pages while held. A short press of the power button opens Kobalt's menu.
- **The orientation sensor** reports tilt differently from a Kobo's. A bridge lets Kobalt see a real sensor, so auto-rotation works, including starting the app upside down or in landscape.
- **Full screen refreshes.** The PocketBook's screen does not clear itself the way a Kobo's does, so the reader asks for a full refresh after a rotation and after sync dialogs close, to get rid of ghosting.
- **Frontlight** warmth in 1 % steps instead of Kobo's ten levels, and a bug that turned the light off on exit was fixed.
- **The sleep screen was re-engineered.** A Kobo lets the reader draw its own sleep screen. The PocketBook firmware shows a fixed image loaded when the app starts, so Kobalt writes its sleep image (page or cover, progress, battery, in the device's orientation) into that file after every page turn and asks the firmware to reload it, timed so a lock right after a page turn does not catch the device half asleep. The power-off screen gets the same page or cover marked "Powered off", as on Kobo, and the boot screen a capture of the page.
- **Reopening the book at boot.** A PocketBook switches itself off after a long standby. Kobalt registers the open book with the firmware (as KOReader does), so the device boots into the page that was being read and reopens the book in Kobalt.
- **The device falling asleep mid-task.** A PocketBook goes into light sleep a few seconds after the last touch, even while an app is working; books stalled on the loading screen because of it. Kobalt keeps the device awake while opening a book, downloading or syncing.
- **Saving before standby and USB.** Progress is saved and flushed every time the device sleeps or is plugged into a computer, because the USB file transfer was seen to lose unsaved writes.
- **Page-turn animation re-engineered.** Kobo screens have a hardware sliding effect the PocketBook lacks, so a strip-by-strip wipe was written, paced so quick turns do not tear.
- **Progress shared with the built-in reader**, through the library's own database and the built-in reader's position format, so the home screen is right and either reader opens where the other left off.
- **Wi-Fi on demand**, since the firmware keeps it off until an app asks: dictionary downloads and KOsync turn it on, and sync reconnects silently to a known network when a book opens or the device wakes.
- **Secure connections.** The firmware ships no certificates Kobalt can use, so the app carries its own.

## Installing and removing Kobalt

The easiest way to install is via [the website](https://kobalt.nicoverbruggen.be). If you are interested in manually installing Kobalt, please read the [installation instructions](doc/installation.md).

> [!TIP]
> If you are using a Kobo or Android device, you can also go to **Settings > About > Manage updates...** and check for updates there. This feature was added in v1.0 beta 11, if you have an earlier version you will need to use the website.

### Install on PocketBook

Download [kobalt-pb.tar.gz](https://github.com/glaucon1984/kobalt/releases/latest/download/kobalt-pb.tar.gz) from the [PocketBook releases](https://github.com/glaucon1984/kobalt/releases) and connect the device over USB (PC Link). On Windows, download [install-kobalt.ps1](https://github.com/glaucon1984/kobalt/releases/latest/download/install-kobalt.ps1) into the same folder and run `powershell -ExecutionPolicy Bypass -File install-kobalt.ps1 L: kobalt-pb.tar.gz` there (your drive letter in place of `L:`). On macOS, Linux or Git Bash, get the repository (the [ZIP of the pocketbook branch](https://github.com/glaucon1984/kobalt/archive/refs/heads/pocketbook.zip) or a clone) and run `platforms/pocketbook/tools/install-kobalt.sh <mount> <package>` from it. The steps, what the installer changes and how to undo it are in [Kobalt on PocketBook](doc/pocketbook.md#install).

## Issues and contributions

This repository contains Kobalt's public source. Report bugs via the [Discussions](https://github.com/nicoverbruggen/kobalt/discussions) tab here on GitHub. Issues are reserved for contributors for managing the project.

If you have a sample book that exhibits an issue, please attach it if you are permitted to do so, this can help find issues more quickly.

## Acknowledgements

For a complete list, please check out [the acknowledgements](doc/acknowledgements.md) document.

### KOReader

[KOReader](https://koreader.rocks/) is an amazing piece of software, and some of its source is used (the renderer, for example) to make this project possible. A big thanks to the contributors of KOReader. If you feel like Kobalt is too limited in its features, you probably want to be using that instead of this.

## Disclaimers

1. This project is not affiliated with Rakuten Kobo Inc. or the tolino alliance. Kobo and tolino are trademarks of their respective owners.
2. The creator of Kobalt does not encourage or endorse the removal of DRM, and Kobalt does not allow for it. Kobalt only opens DRM-free books. Support your favorite author by purchasing their books.
3. This project was made with the help of agentic engineering with models from OpenAI and Anthropic. I would not have been able to make this project otherwise. Instructions intended for agents are included in [AGENTS.md](AGENTS.md).

## License

Like KOReader, this project is available under an open source license. Kobalt's own source code uses the MIT license in [LICENSE](LICENSE). Blaze and its changes to CREngine use GNU GPL v2 or later, and Qt patches use Qt's licenses. Third-party code and assets retain their own licenses and notices.

The combined package includes GPL and AGPL code and is distributed under GNU AGPL v3, without warranty. Binary releases include the corresponding source and dependency sources.
