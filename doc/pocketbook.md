# Kobalt on PocketBook

Kobalt runs on PocketBook e-readers as a standalone app that opens EPUBs from the device's own
library. It was ported and is tested on a PocketBook Era Lite (PB710, firmware 6.11); other
PocketBook models with the same firmware generation should work but have not been tried. This
page covers installing and using it. [Building](building.md#pocketbook) covers the build, and
[PocketBook port notes](pocketbook-notes.md) is the development log.

> [!IMPORTANT]
> Keep a backup of your books and reading data before trying it. The installer changes a few
> firmware configuration files (it keeps a copy of each next to the original) and Kobalt writes
> its progress into the library's database, exactly as the built-in reader does.

## What works

- Opening DRM-free EPUBs from the library: Kobalt is the default reader for EPUBs after the
  install, as on Kobo, and a choice in the long-press **Open with** menu; the installer can
  leave the existing default instead.
- Kobalt's reader as on Kobo: fonts, margins, justification, dark mode, header and footer,
  bookmarks, annotations and their export, dictionaries, search, table of contents.
- The physical page-turn buttons, which also swap sides when the device is held upside down;
  holding one keeps turning pages. A short press of the power button opens Kobalt's menu.
- Automatic rotation from the gravity sensor, including starting in landscape or upside down,
  within Kobalt's rotation setting (portrait only, landscape only, or both), also for the
  loading screen and the resumed page before the book is open.
- Frontlight brightness and warmth in 1 % steps, from the light panel or the edge swipe. The
  light panel can also follow the brightness and warmth schedules set in the PocketBook's
  frontlight settings, each with its own option; a manual change of that value turns its
  schedule off, as on Kobo.
- The sleep screen is one of Kobalt's designs (Settings → System → Sleep and power-off screen:
  the current page, the cover with a bookmark or a card, and the designs that draw a whole
  screen of their own), with progress and battery, in the
  orientation the device is held in; the "PNG over text" design draws a transparent PNG of
  yours from `applications/kobalt/screensaver` over the dimmed page, and the Custom design can
  use an image of yours from `applications/kobalt/wallpapers` as its background and give power
  off a look of its own. Otherwise the power-off screen shows the same design marked
  "Powered off" (as on Kobo, so a switched-off device is told from a sleeping one at a glance),
  and the boot screen shows the page as it was, when the PocketBook's Power-off logo and Boot
  logo settings (Settings → Personalize → Logos) are the book cover.
- A device that switched itself off (or was switched off from the lock screen) boots into the
  page that was being read and reopens the book in Kobalt, when the PocketBook's "Open last
  book at startup" setting is on.
- Reading progress shared with the built-in reader: the home screen shows Kobalt's progress
  and the built-in reader opens where Kobalt left off, and vice versa.
- Highlights in the PocketBook's **Notes**: what is highlighted in Kobalt is listed there under
  its book, also for a book the built-in reader never opened. They are written when the device
  sleeps and when the book is closed. One way only: Kobalt does not show the notes made in the
  built-in reader, and a Kobalt highlight deleted in Notes stays in Kobalt. The page Notes
  shows is Kobalt's page number at the last time the book was open, so it follows Kobalt's
  font and layout settings, not the built-in reader's. The built-in reader lists these
  highlights but does not always draw them on the page: that needs its own page numbers.
- KOsync progress sync (Settings → Sync), with Wi-Fi brought up automatically when needed. The
  sync at book open and at wake connects in the background: when the home network is out of
  reach (travel, a router down), the reader stays usable while the firmware gives up.
- Dictionary downloads from Kobalt's catalogue inside the app, and user fonts from a folder.
- [Lua plugins](plugins.md), such as Dave Allie's
  [X-Ray](https://github.com/daveallie/kobalt-plugins), from `applications/kobalt/plugins/`,
  with sidecar files beside the books. The plugin system is his too, merged here from
  [his branch](https://github.com/daveallie/kobalt/tree/feature/plugins) ahead of upstream.

- Updates from inside the reader (Settings → About → Manage updates), from this fork's own
  PocketBook releases; see [Updates](#updates). Not tried on a device yet.

Not done: a proper PocketBook package format (the first installation is by copying files),
landscape has had little testing, and the port has only been run on one device model.

## Install

1. Download the package, [kobalt-pb.tar.gz](https://github.com/glaucon1984/kobalt/releases/latest/download/kobalt-pb.tar.gz),
   from the latest [PocketBook release](https://github.com/glaucon1984/kobalt/releases) (or
   build it, see [Building](building.md#pocketbook)), and the installer for your system:
   - Windows: [install-kobalt.ps1](https://github.com/glaucon1984/kobalt/releases/latest/download/install-kobalt.ps1),
     from the same release, into the same folder as the package.
   - macOS, Linux, or Git Bash on Windows: [install-kobalt.sh](https://github.com/glaucon1984/kobalt/blob/pocketbook/platforms/pocketbook/tools/install-kobalt.sh)
     needs the files around it, so get the whole repository: the
     [ZIP of the pocketbook branch](https://github.com/glaucon1984/kobalt/archive/refs/heads/pocketbook.zip),
     unpacked anywhere, or `git clone -b pocketbook https://github.com/glaucon1984/kobalt`.
2. Connect the PocketBook over USB and choose **PC Link**, so its storage mounts as a drive.
3. Run the installer with the device's drive and the package.

   **Windows (PowerShell, nothing else needed).** Open PowerShell in the folder with the two
   files (in Explorer, right-click the folder, *Open in Terminal*) and run, with your device's
   drive letter in place of `L:`:

   ```powershell
   powershell -ExecutionPolicy Bypass -File .\install-kobalt.ps1 L: .\kobalt-pb.tar.gz
   ```

   The `-ExecutionPolicy Bypass` part lets this one script run under Windows' default policy,
   which blocks downloaded scripts; it changes no setting. The script uses `tar.exe`, part of
   Windows since 2018. From a checkout the script is `platforms\pocketbook\tools\install-kobalt.ps1`
   and the package defaults to `build\pocketbook\kobalt-pb.tar.gz`.

   **macOS, Linux, or Git Bash on Windows.** From the unpacked ZIP or the clone:

   ```sh
   sh platforms/pocketbook/tools/install-kobalt.sh /l ~/Downloads/kobalt-pb.tar.gz
   ```

   On Windows `/l` is the `L:` drive; on macOS the mount is `/Volumes/<device name>`, on Linux
   usually `/media/<user>/<device name>`. Python 3 is needed for the home-screen step.

   Both installers do the same things and can be run again to update.

   The install makes Kobalt the default reader for EPUBs, as on Kobo: the app the firmware
   opens a book with when that book has no "Open with" choice of its own (a per-book choice
   still wins). To keep the existing default (usually KOReader or the built-in reader) and have
   Kobalt only in the "Open with" menu, add `-KeepDefaultReader` to the PowerShell command, or
   set `KOBALT_KEEP_DEFAULT_READER=1` for the shell one:

   ```sh
   KOBALT_KEEP_DEFAULT_READER=1 sh platforms/pocketbook/tools/install-kobalt.sh /l kobalt-pb.tar.gz
   ```
4. Eject the device and open an EPUB from the library; it opens in Kobalt. A book that already
   has an "Open with" choice keeps it: long-press it, choose **Open with** and pick **Kobalt**.

What the installer does, in case you prefer to do it by hand:

- Puts the app in `applications/kobalt/` (binary `kobalt-pb`, `assets/`, the CA bundle
  `cacert.pem`, the package's `version`) and the launcher script `kobalt.app` in
  `applications/` and in `system/bin/`, and removes `applications/kobalt/update/`, where an
  [update](#updates) from inside the reader keeps its download and the previous version.
  The firmware runs file handlers from `system/bin`, that is why the launcher is in both places.
  Kobalt's settings, bookmarks and dictionaries live in `applications/kobalt/profile/` and
  `applications/kobalt/dictionaries/`; those are kept across updates, as are the plugins in
  `applications/kobalt/plugins/` and their data in `applications/kobalt/plugin-data/`, and
  your sleep screen images in `applications/kobalt/screensaver/` and
  `applications/kobalt/wallpapers/`.
- Adds `kobalt.app` to the EPUB line of `system/config/extensions.cfg` (the "Open with" list),
  first on the line, since the first app listed is what opens a book that has no "Open with"
  choice of its own; after the existing default with the keep-default option. A copy of the
  original is kept as `extensions.cfg.before-kobalt`.
- Registers the name and icon for the Apps screen: copies two 8-bit BMP icons to
  `applications/icons/`, adds `@kobalt=Kobalt` to `system/language/en.txt` and an entry for
  `kobalt.app` to `system/config/desktop/view.json` (copy kept as `view.json.before-kobalt`).
  This part is `platforms/pocketbook/tools/pocketbook-desktop.py`.

Updating is the same command again; the profile and dictionaries are untouched. A version that
has the updater can also update itself, below.

### Updates

Kobalt can update itself over Wi-Fi from this fork's PocketBook releases. The version that
brings this has to be installed over USB once, as above; the ones after it can come this way.

- Check by hand: Settings → About → Manage updates… → Check for updates now. Kobalt turns Wi-Fi
  on through the PocketBook, which may show its network dialog.
- Check daily: Automatically check for updates → Daily, in the same sheet. Off by default. The
  daily check runs when a book opens while Wi-Fi is already on, and never turns Wi-Fi on.
- Update channel: Beta takes the published releases. Nightly also takes releases marked as
  pre-release on GitHub, when there is one to try.
- When a newer version is found, Kobalt names it and its size. Update Now downloads it (about
  58 MB), checks it against the size and checksum GitHub records for the release, and unpacks
  it. A card shows the progress; Cancel stops it.
- When the download is unpacked, Kobalt says so and closes the book by itself (your place is
  saved as at any close). The new version is put in place when you open a book again, which
  takes a second or two longer than usual that once, and the first page says which version
  this is.
- Putting the device to sleep or plugging it into a computer stops a download. What arrived is
  kept, and Retry Download, or the next check, continues from there.
- If the new version does not get as far as showing a page in two attempts, the third opens
  the book with the previous version again and says so. Your reading data is put back as it
  was before the update. That version is then not offered by the daily check again; a check by
  hand still offers it.
- The previous version is kept on the device until the next update (about 110 MB), so that
  you can go back to it yourself; see [Going back to the previous version](#going-back-to-the-previous-version).
- An update needs about 230 MB free while it runs.
- An update replaces Kobalt's program, fonts and other bundled files, and its launcher. It
  leaves the profile, dictionaries, fonts of your own, plugins and sleep screen images alone.
  The home-screen icon and the "Open with" entry are not part of it; a release that changes
  those says so and needs the installer.
- Installing over USB always works, also to go to an older version, and clears anything an
  update left in `applications/kobalt/update/`.

### Going back to the previous version

An update from inside the reader keeps what it replaced in
`applications/kobalt/update/previous/`, until the next update replaces it in turn:

| In `update/previous/` | What it is |
| --- | --- |
| `kobalt-pb`, `cacert.pem`, `assets/`, `version` | The previous program and its bundled files, as they were in `applications/kobalt/`. `version` names it. |
| `kobalt.app` | The previous launcher, as it was in `applications/` and `system/bin/`. |
| `profile/` | A copy of the files of `applications/kobalt/profile/config/` (settings, the reading database, the KOsync account), taken at the moment of the update. Not its folders: dictionaries and caches were never moved. |

Use this when the new version opens books but something in it is wrong. (When it does not get
as far as a page, Kobalt goes back by itself at the third attempt.) There are three ways, from
the least to the most work.

**Let the launcher do it.** Connect the device over USB and create an empty file named
`rollback` in `applications/kobalt/update/`, with your device's drive letter or mount point:

```powershell
New-Item -ItemType File L:\applications\kobalt\update\rollback
```

```sh
: > /l/applications/kobalt/update/rollback
```

Eject and open a book. The launcher puts the previous program, bundled files and launcher back
before the book opens, and the first page says so. `update/previous/` and the `rollback` file
are gone afterwards. Your reading data stays as the newer version left it, so nothing you read
since the update is lost. If the older version cannot read what the newer one saved, it starts
with fresh settings and moves the newer files into
`applications/kobalt/profile/config/backups/`, with a notice.

**Copy the files yourself.** If the first way does not work (it depends on the launcher), do
over USB what the launcher would have done:

1. Copy `kobalt-pb`, `cacert.pem` and `version` from `update/previous/` into
   `applications/kobalt/`, over the ones there.
2. Delete `applications/kobalt/assets/` and copy `update/previous/assets/` in its place.
3. Copy `update/previous/kobalt.app` to `applications/kobalt.app` and to
   `system/bin/kobalt.app`, over the ones there.
4. Delete `applications/kobalt/update/`, so that nothing of the update is left for the launcher
   to act on.

Reading data is not part of these steps. Only if the older version cannot work with it: copy
the files in `applications/kobalt/profile/config/` (not its folders) somewhere safe, delete
them there, and copy the files of `update/previous/profile/` in, before step 4. That brings back
the settings, bookmarks and highlights of the moment of the update; what Kobalt saved since
then is in the copy you made. The PocketBook's own record of your place in each book is not
affected either way.

**Install the older release over USB.** Any release's `kobalt-pb.tar.gz` installs with the
[installer](#install), whatever is on the device, and removes `applications/kobalt/update/`.

The older version will offer the newer one again when it checks for updates. A version it
went back from by itself is not offered by the daily check, only by a check by hand; one you
went back from yourself is offered by both, so switch the daily check off if you do not want
to be asked.

### Uninstall

Delete `applications/kobalt/`, `applications/kobalt.app`, `system/bin/kobalt.app` and the two
`applications/icons/desktop_app_kobalt*.bmp` files, and restore `extensions.cfg` and `view.json`
from their `.before-kobalt` copies (or remove the `kobalt` entries from them). The sleep screen
image is `system/resources/Line/taskmgr_lock_background.bmp`; the original is next to it as
`taskmgr_lock_background.bmp.orig`. The power-off image is `system/logo/bookcover` (with a
`bookcover.orig` copy of what was there before). The boot logo lives in the device's flash and
is replaced by picking another in Settings → Personalize → Logos → Boot logo. The library database keeps the progress Kobalt wrote, as it
would for the built-in reader; a copy from before Kobalt's first write is
`system/explorer-3/explorer-3.db.before-kobalt`.

## Using it

- **Fonts**: drop `.ttf`, `.otf` or `.ttc` files into `applications/kobalt/fonts/` (a flat
  folder); they appear in Kobalt's font list at the next start.
- **Dictionaries**: Settings → Dictionaries lists Kobalt's catalogue and downloads inside the
  app (Wi-Fi is turned on for it). Without Wi-Fi, download the `<id>.zip` on a computer and put
  it in `applications/kobalt/dictionaries/`; it is installed at the next start.
- **A dictionary of your own**: see [Your own dictionaries](#your-own-dictionaries) below.
- **Plugins**: copy a plugin's folder, named after its id, into `applications/kobalt/plugins/`
  (for X-Ray, `applications/kobalt/plugins/xray/` with `plugin.json` and `main.lua`); it loads
  when the next book opens, and Settings → System → Plugins lists it. A sidecar file goes
  beside its book in the library folder, for example `Count Zero.xray.json` next to
  `Count Zero.epub`; the library does not list `.json` files. What plugins save is in
  `applications/kobalt/plugin-data/`. Updates leave both folders alone. See
  [Lua plugins](plugins.md).
- **KOsync**: Settings → Sync. Signing in and syncing bring Wi-Fi up through the firmware,
  which may show its network dialog the first time. Automatic sync checks the server when a
  book opens and when the device wakes, using a known network silently.
- **Wi-Fi** otherwise stays as the firmware left it; Kobalt turns it on only for the features
  above.
- **Standby**: the sleep screen is updated a moment after each page turn while the device is
  awake; the lock screen the firmware shows is therefore the page you were reading. The same
  page or cover under a "Powered off" tile is written to the firmware's power-off cover file at
  every standby (and at most every 30 s while reading, for a power-off straight from a page). A capture of the page
  is stored as the boot logo (through the firmware's own tool, which takes a few seconds in the
  background) after the book opens and at each standby. When the book is opened again after a
  power-off (by the firmware at boot, or by hand), Kobalt shows that capture while the book
  loads, so the boot goes from the page to the same page, with a small loading bar at the
  top-left over the header (where the firmware shows its own while it launches an app) that
  fills as the book opens: the page is not live until the bar is gone. The capture is used only once the
  device has been powered off since it was taken, and only within the first three minutes
  after the boot (the firmware's relaunch of the book, or an open from the home screen right
  after it): a book that was closed in Kobalt, or left by
  connecting the device to a PC and opened again without a power-off in between, or opened
  later in the day, shows the
  usual loading screen, and so does any other book. A power-off
  straight from a page, without a standby first, shows the capture of the last standby or open
  at the next boot.
- **The firmware's own screens**: choosing "Use PocketBook's screen" in Kobalt's
  Settings → System → Sleep and power-off screen removes Kobalt's lock image (the firmware draws its own picture again)
  and writes the book's plain cover to the power-off file, as the built-in reader does. The
  power-off logo is then the firmware's choice in Settings → Personalize → Logos: "Book cover"
  shows the cover of the book being read, the default or your own pictures show those. The boot
  capture is kept in every mode, so a power-off with the book open still boots into the page.
- **A book hidden from the sleep screens** (Settings → System, the book's own option) leaves
  neither its cover nor a page in any of these screens: the sleep and power-off screens are
  Kobalt's private design without the book (also when "Use PocketBook's screen" is chosen,
  since the power-off file would otherwise hold the cover), the boot logo is a blank sheet
  instead of the page, and a blank sheet replaces the cover where the close and a USB plug
  leave one. A boot into such a book goes from the blank sheet to the live page.
- **After the book is closed**, in every mode, the firmware's screens are its own again: Kobalt
  removes its lock image and leaves the book's plain cover in the power-off file and as the
  boot logo, as the built-in reader does, so a standby or power-off from the library shows
  what the PocketBook settings say. Plugging the device into a computer while a book is open
  does the same for the power-off file, since choosing PC Link ends Kobalt without a close (the
  firmware's prompt must not be disturbed then, so the task manager picks up the removed lock
  image at the next app launch, and the boot logo keeps the last page); if Charge is chosen
  instead, Kobalt carries on with the book and writes its sleep image again.
- **Automatic power-off**: when the PocketBook switches itself off after a standby (its
  Power-off timeout), the firmware wakes the device for a moment to do it, which used to light
  the screen and show the page for a few seconds on the way to the power-off screen. When a
  wake arrives at the moment the firmware's power-off timer is due, Kobalt now keeps the page
  off, switches the light off again and lets the firmware power off. The firmware keeps the
  light off across that power-off, so Kobalt switches it back on (with the brightness schedule,
  if it was on) when it starts again. Waking the device by hand works as before; a press in the
  last seconds before the timer was due shows the page after a short delay. Kobalt's brightness
  slider switches the light on from zero, as the firmware's own panel does.
- **Reopening at boot**: Kobalt registers the open book with the firmware the way KOReader
  does, so the firmware's "Open last book at startup" (on by default) launches Kobalt with it
  after a power-off. Closing the book in Kobalt clears that, and the device boots to its home
  screen as usual.
- **Logs**: `applications/kobalt/kobalt.log` on the device. Attach it when reporting a problem.

### Your own dictionaries

Kobalt looks words up in one dictionary per language pair (`en-en`, `es-es`, `en-es`…), from
its own catalogue, and it only loads dictionaries in the exact form its installer produces, so
copying another dictionary's files over one of them does not work. `convert-dictionary.py`
converts a StarDict dictionary of yours on a computer and installs it in place of the catalogue
dictionary of one language pair. It needs Python 3.8 or later and nothing else.

1. In Kobalt, install the catalogue dictionary for the language pair you want to replace
   (Settings → Dictionaries). Its place is what your dictionary takes.
2. Connect the device over USB and run, from a checkout or the ZIP of this branch, with the
   device's drive or mount point, the language pair, and the dictionary's folder or `.ifo` file:

   ```sh
   python platforms/pocketbook/tools/convert-dictionary.py L: en-en path/to/my-dictionary
   ```

   Words after the dictionary are looked up in the result, as a check:
   `… en-en path/to/my-dictionary harbour harbours`.
3. Eject the device. Lookups in books of that language now use your dictionary.

What to expect:

- **Formats**: StarDict dictionaries whose definitions are HTML, XDXF or plain text (the
  `sametypesequence` line of the `.ifo` says `h`, `x` or `m`), with a `.dict` or `.dict.dz`
  body. Other kinds are refused with a message. `--format html|xdxf|text` overrides the guess.
- **Inflected forms**: a plural or a verb form finds its base word when the dictionary lists it
  in its own `.syn` file, or when the catalogue dictionary it replaces knows the form and your
  dictionary has the base word. `--no-forms` leaves the catalogue's forms out.
- **One dictionary per language pair.** Kobalt keeps showing the catalogue's name for it; the
  source line under a definition names yours (`--name "…"` sets that text).
- **Going back**: the catalogue dictionary is copied to `kobalt-dictionary-backup/` in the
  folder you ran the command from (`--backup` chooses another), and the same command with
  `--restore` instead of a dictionary puts it back. Removing the dictionary in Kobalt and
  downloading it again does the same.
- `--output <folder>` writes the converted dictionary there and leaves the device alone;
  `--check <folder> <pair> [word…]` reads such a folder back by the rules of Kobalt's reader.

**Beside the catalogue's instead of in its place** (since 0.12.0): Kobalt also
reads StarDict dictionaries unpacked in folders under `applications/kobalt/dictionaries/` and
lists them in the lookup chooser next to the downloaded ones, so a dictionary of yours and the
catalogue's can both be used. Kobalt takes them as they are only in its own form (StarDict 2.4.2,
HTML definitions, a `.dict.dz` body, an optional `.syn`); it writes its indexes beside their
files when a book opens, so close and reopen the book after adding, replacing or removing one.
Other dictionaries are skipped. `--folder` converts into that form and installs there, under the
dictionary's own name, leaving the language pair's slot as it is; the pair only says which
language the dictionary is for and lends its inflected forms:

```sh
python platforms/pocketbook/tools/convert-dictionary.py L: en-en path/to/my-dictionary --folder --name "My dictionary"
```

Running it again with the same name replaces that folder. The catalogue zips that the offline
install takes (`<id>.zip`) go in the same folder; they are not read as dictionaries.

The tool was written against Kobalt v1.0-beta.7 and depends on how that version stores an
installed dictionary; it checks its own output by the reader's rules before it installs.
Use it with dictionaries you have the right to use.

## What had to change for PocketBook

Kobalt was built for Kobo devices. Almost everything in the port exists because a PocketBook
does the same things in a different way.

Getting it to run at all:

- **Building for a different kind of device.** PocketBooks run older system software than
  Kobalt expects, so the app and its graphics library (Qt) were compiled with a toolchain that
  pairs a modern compiler with the PocketBook SDK's system libraries.
- **Drawing on the screen.** Kobalt talks to a Kobo's screen directly. On a PocketBook, apps
  draw through the firmware's display layer (inkview), so a Qt platform plugin was written that
  lets Kobalt paint pages, menus and dialogs on the e-ink screen and receive touches and keys.
- **Launching from the library.** The firmware only runs reader apps installed in a specific
  place and listed in its file-type settings; the installer handles that, plus the name and icon.

Hardware that behaves differently:

- **Physical page buttons** are forwarded to the reader and swap sides upside down; a held
  button keeps turning pages, as in the built-in reader. What each button does while reading
  (previous page, next page, nothing) is chosen in Settings → Controls → Hardware buttons; "upper"
  and "lower" mean the button's position as the device is held, so the chosen actions swap sides
  with the screen, like the defaults.
- **Disable standby while reading** (a beta 7 option) is not offered: the PocketBook's automatic
  standby belongs to the firmware, and Kobalt has no way to hold it off.
- **Power and menu buttons**: a short press opens Kobalt's menu.
- **The orientation sensor** reports tilt differently from a Kobo's; a bridge lets Kobalt see a
  real sensor, so auto-rotation works, including starting the app upside down or in landscape.
- **Full screen refreshes.** The PocketBook's screen does not clear itself the way a Kobo's does,
  so the reader asks for a full refresh after a rotation and after sync dialogs close, to get
  rid of ghosting.
- **Frontlight**: the PocketBook's finer warmth control is exposed in 1 % steps, and a bug that
  turned the light off on exit was fixed.

Sleep and standby:

- **The sleep screen was re-engineered.** A Kobo lets the reader draw its own sleep screen. The
  PocketBook firmware shows a fixed image it loads when the app starts, so Kobalt writes its
  sleep image into that file after every page turn and asks the firmware to reload it, timed so
  a lock pressed right after a page turn does not catch the device half asleep. The same image
  goes to the firmware's power-off cover file, and a capture of the page becomes the boot logo
  through the firmware's own tool, so neither screen is left showing another app's picture of
  another book.
- **Reopening the book at boot.** The firmware remembers which book a task has open only when
  the app tells it (a marker file and the task's subtask info, as KOReader does); Kobalt does so
  now, so a device that switched itself off boots into the page and reopens the book.
- **The device falling asleep mid-task.** A PocketBook goes into light sleep a few seconds after
  the last touch, even while the app is working; books stalled on the loading screen because of
  it. Kobalt keeps the device awake while opening a book, downloading or syncing, and for the
  seconds in which it counts the pages of a book after the first page turns (minutes for a
  very large book, five at most). The parsed book is then kept in
  `applications/kobalt/profile/config/.cache/` (128 MB at most; it can be deleted at any time),
  so the next time the book opens its page counts are there within seconds.
- **Saving before standby and USB.** Progress is saved and flushed every time the device sleeps
  or is plugged into a computer, because the USB file transfer was seen to lose unsaved writes.

Reading and the library:

- **Page-turn animation re-engineered.** Kobo screens have a hardware sliding effect that the
  PocketBook lacks, so a strip-by-strip wipe was written, paced so quick turns do not tear.
- **Progress shared with the built-in reader**, through the library's own database and the
  built-in reader's position format.
- **Highlights in Notes**, written into the database the built-in reader keeps its notes in,
  with the book's entry made from the library's record when the built-in reader never opened it.
- **Fonts** from a dedicated folder, since the firmware's font folder is laid out differently.

Network:

- **Wi-Fi on demand**, since the firmware keeps it off until an app asks.
- **Secure connections**: the firmware ships no certificates Kobalt can use, so the app carries
  its own, which makes dictionary downloads, KOsync and updates possible.
- **Updates from inside the reader.** On Kobo the updater replaces a package that a bootstrap
  inside the firmware loads. A PocketBook app is a launcher script and a program on the user's
  storage, so the program downloads and unpacks the new version, and the launcher, which runs
  first on every start, swaps it in and puts the old one back if the new one does not show a
  page.
