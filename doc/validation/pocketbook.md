# PocketBook checks

Label `pocketbook`. Build `linux-tests` (or `mac-tests`), then run `ctest --preset linux -L pocketbook` from `platforms/desktop/`. `ctest --preset linux -N -L pocketbook` lists its tests.

These checks cover the part of the PocketBook port that runs without the device: the updater inside the reader. The rest of the port (the inkview platform plugin, the host, the firmware's files) is validated on the device and logged in [PocketBook port notes](../pocketbook-notes.md).

- `platform.pocketbook-update` builds `platforms/pocketbook/update/` with the native Qt. It serves a release list and a package from a small HTTP server on the loopback interface. Plain HTTP is accepted only for that server's own origin, which is how the HTTPS-only rule is exercised: a redirect to any other plain-HTTP host is refused.
- `platform.pocketbook-launcher` runs `tests/pocketbook_launcher.sh`, which starts the real launcher, `platforms/pocketbook/device/kobalt.app`, against a temporary folder that stands for the device's storage. `KOBALT_PB_ROOT` points the launcher at that folder. The binary is a shell script that records how it was started. The interrupted swap and rollback are made by hand: the test builds the files as a cut at that point leaves them, then starts the launcher.
- The launcher test takes the shell as its third argument. Run it under the shells the firmware's may resemble: `sh tests/pocketbook_launcher.sh platforms/pocketbook/device/kobalt.app /tmp/launcher sh` inside an Alpine container runs it with BusyBox ash and BusyBox's file commands.
- `kobalt-pocketbook-update-tests --package <kobalt-pb.zip> <X.Y.Z>` is not a registered test. It unpacks a built package with the device's staging code into a temporary folder and prints what it staged, or why the updater would refuse it. Run it on a release's ZIP before publishing.

Known gaps, all of which need the device:

- The firmware's shell and file commands, and its FAT storage, under the launcher's renames.
- Wi-Fi through `NetConnect`, TLS with the packaged CA bundle, and a download across the firmware's Wi-Fi timeout.
- Keep-awake during a job, and the job's end at a standby or a USB plug.
- The progress card and the notices on the panel.
