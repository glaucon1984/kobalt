#!/bin/sh
# The PocketBook launcher's half of an update (platforms/pocketbook/device/kobalt.app), run for
# real against a folder that stands for the device's storage: the swap of a staged package, the
# trial that follows it, the rollback, and each of them picked up again after a cut in the
# middle. The binary is a script here that records how it was started; "accepts" stands for
# the reader showing its first page.
# Usage: pocketbook_launcher.sh <path to kobalt.app> [folder for scratch files] [shell]
set -u
launcher=$1
scratch=${2:-${TMPDIR:-/tmp}}
shell=${3:-sh}
mkdir -p "$scratch"
work=$(mktemp -d "$scratch/pocketbook-launcher.XXXXXX") || exit 2
trap 'rm -rf "$work"' EXIT
failures=0

fail() {
    echo "FAIL: $case_name: $*" >&2
    failures=$((failures + 1))
}
check() {
    # check <description> <test arguments...>
    what=$1
    shift
    test "$@" || fail "$what"
}
same() {
    # same <description> <file> <expected content>
    [ -f "$2" ] && [ "$(cat "$2")" = "$3" ] || fail "$1 (found: $(cat "$2" 2>/dev/null))"
}

# A binary of version $2 in folder $1. It appends "<version> <arguments>" to $ROOT/ran, and with
# "accepts" as $3 removes update/trial, as the reader does once a page is shown. Any version
# rewrites the profile's files the way a migration would.
binary() {
    cat > "$1/kobalt-pb" <<EOF
#!/bin/sh
echo "$2 \$*" >> "\$KOBALT_PB_ROOT/ran"
echo "written by $2" > "\$KOBALT_PB_ROOT/applications/kobalt/profile/config/kobalt.sqlite"
: > "\$KOBALT_PB_ROOT/applications/kobalt/profile/config/kobalt.sqlite-wal-$2"
[ "${3:-}" = accepts ] && rm -f "\$KOBALT_PB_ROOT/applications/kobalt/update/trial"
exit 0
EOF
    chmod +x "$1/kobalt-pb"
}

# A device with version 0.13.0 installed over USB, a profile, and the user's own folders.
device() {
    case_name=$1
    ROOT=$work/$1
    DIR=$ROOT/applications/kobalt
    U=$DIR/update
    mkdir -p "$DIR/assets/fonts" "$DIR/profile/config/dictionaries/en-en" "$DIR/dictionaries" \
        "$DIR/plugins/xray" "$ROOT/system/bin"
    cp "$launcher" "$ROOT/applications/kobalt.app"
    cp "$launcher" "$ROOT/system/bin/kobalt.app"
    chmod +x "$ROOT/applications/kobalt.app" "$ROOT/system/bin/kobalt.app"
    binary "$DIR" 0.13.0 accepts
    echo 0.13.0 > "$DIR/version"
    echo "old font" > "$DIR/assets/fonts/font.ttf"
    echo "old manifest" > "$DIR/assets/manifest.json"
    echo "old certificates" > "$DIR/cacert.pem"
    echo "reading data of 0.13.0" > "$DIR/profile/config/kobalt.sqlite"
    echo "settings" > "$DIR/profile/config/reader-settings.json"
    echo "a dictionary" > "$DIR/profile/config/dictionaries/en-en/en-en.dict.dz"
    echo "a plugin" > "$DIR/plugins/xray/main.lua"
    : > "$ROOT/ran"
}

# A package of version $1 as the binary stages it; $2 says whether its reader shows a page.
stage() {
    S=$U/staged
    mkdir -p "$S/assets/fonts"
    binary "$S" "$1" "${2:-accepts}"
    echo "$1" > "$S/version"
    echo "new font" > "$S/assets/fonts/font.ttf"
    echo "new manifest" > "$S/assets/manifest.json"
    echo "new certificates" > "$S/cacert.pem"
    { cat "$launcher"; echo "# launcher of $1"; } > "$S/kobalt.app"
    chmod +x "$S/kobalt.app"
    echo "$1" > "$S/ready"
}

# Starts the launcher the way the firmware does, with the book as its argument.
start() {
    KOBALT_PB_ROOT=$ROOT "$shell" "$ROOT/system/bin/kobalt.app" "$@" > "$ROOT/output" 2>&1
}
last_run() {
    tail -n 1 "$ROOT/ran"
}
user_data_intact() {
    same "the dictionary is untouched" "$DIR/profile/config/dictionaries/en-en/en-en.dict.dz" "a dictionary"
    same "the plugin is untouched" "$DIR/plugins/xray/main.lua" "a plugin"
    same "the settings are there" "$DIR/profile/config/reader-settings.json" "settings"
}
new_version_in_place() {
    same "the version file" "$DIR/version" "$1"
    same "the assets" "$DIR/assets/fonts/font.ttf" "new font"
    same "the certificates" "$DIR/cacert.pem" "new certificates"
    check "the launcher in applications" "$(tail -n 1 "$ROOT/applications/kobalt.app")" = "# launcher of $1"
    check "the launcher in system/bin" "$(tail -n 1 "$ROOT/system/bin/kobalt.app")" = "# launcher of $1"
    check "nothing staged is left" ! -e "$U/staged"
    check "no swap marker is left" ! -e "$U/applying"
}
old_version_in_place() {
    same "the version file" "$DIR/version" 0.13.0
    same "the assets" "$DIR/assets/fonts/font.ttf" "old font"
    same "the asset manifest" "$DIR/assets/manifest.json" "old manifest"
    same "the certificates" "$DIR/cacert.pem" "old certificates"
    check "the launcher in applications" "$(tail -n 1 "$ROOT/applications/kobalt.app")" = "$(tail -n 1 "$launcher")"
    check "the launcher in system/bin" "$(tail -n 1 "$ROOT/system/bin/kobalt.app")" = "$(tail -n 1 "$launcher")"
    check "nothing staged is left" ! -e "$U/staged"
    check "no markers are left" ! -e "$U/applying" -a ! -e "$U/reverting" -a ! -e "$U/trial"
    check "the previous version's copy is gone" ! -e "$U/previous"
}

# Without an update the launcher starts the binary with the book, also one with spaces.
device plain
start "/mnt/ext1/Books/A Book, with spaces.epub"
check "the binary got the book" "$(last_run)" = "0.13.0 /mnt/ext1/Books/A Book, with spaces.epub"
check "no update folder is made" ! -e "$U"
start
check "a start without a book" "$(last_run)" = "0.13.0 "

# A staged package is swapped in and started; the reader's first page ends the trial.
device update
stage 0.14.0 accepts
start book.epub
check "the new binary ran with the book" "$(last_run)" = "0.14.0 book.epub"
new_version_in_place 0.14.0
same "the binary is told once" "$U/result" "updated 0.14.0"
check "the trial ended with the page" ! -e "$U/trial"
same "the old binary is kept" "$U/previous/version" 0.13.0
same "the old assets are kept" "$U/previous/assets/fonts/font.ttf" "old font"
same "the profile as 0.13.0 left it is kept" "$U/previous/profile/kobalt.sqlite" "reading data of 0.13.0"
check "the launcher started over once" "$(grep -c '^launcher: .* argv' "$DIR/kobalt.log")" -eq 2
user_data_intact
start book.epub
check "later starts are plain" "$(last_run)" = "0.14.0 book.epub"
check "and count nothing" ! -e "$U/trial"

# A version that never shows a page gets two starts; the third brings the previous one back,
# with the profile as it was before the new version ran.
device rollback
stage 0.14.0 fails
start book.epub
same "first start counted" "$U/trial" 1
check "the new binary ran" "$(last_run)" = "0.14.0 book.epub"
same "the new version rewrote the profile" "$DIR/profile/config/kobalt.sqlite" "written by 0.14.0"
start
same "a start without a book is not counted" "$U/trial" 1
start book.epub
same "second start counted" "$U/trial" 2
check "the new binary ran again" "$(last_run)" = "0.14.0 book.epub"
start book.epub
check "the third start runs the previous binary" "$(last_run)" = "0.13.0 book.epub"
old_version_in_place
same "the binary is told" "$U/result" "rolled-back 0.14.0"
same "the version is not offered unasked again" "$U/skip" 0.14.0
check "the new version's journal is out of the profile" ! -e "$DIR/profile/config/kobalt.sqlite-wal-0.14.0"
same "what the new version wrote is kept aside" \
    "$DIR/profile/config/backups/update-0.14.0/kobalt.sqlite" "written by 0.14.0"
check "with its journal" -e "$DIR/profile/config/backups/update-0.14.0/kobalt.sqlite-wal-0.14.0"
user_data_intact
# (The stand-in 0.13.0 binary writes the profile at every start, so its content now is its own.)
start book.epub
check "the previous version keeps running" "$(last_run)" = "0.13.0 book.epub"
check "and is not on trial" ! -e "$U/trial"

# The same version staged again by hand (a manual check offers it) clears the skip mark.
stage 0.14.0 accepts
start book.epub
check "the retried version ran" "$(last_run)" = "0.14.0 book.epub"
check "the skip mark is gone" ! -e "$U/skip"

# The power went during a swap, after the binary was set aside and before the new one was in.
device cut-swap
stage 0.14.0 accepts
mkdir -p "$U/previous/profile"
cp "$ROOT/applications/kobalt.app" "$U/previous/kobalt.app"
cp "$DIR/profile/config/kobalt.sqlite" "$U/previous/profile/"
: > "$U/applying"
mv "$DIR/assets" "$U/previous/assets"
mv "$U/staged/assets" "$DIR/assets"
mv "$DIR/kobalt-pb" "$U/previous/kobalt-pb"
start book.epub
check "the swap is finished and the new binary runs" "$(last_run)" = "0.14.0 book.epub"
new_version_in_place 0.14.0
same "what was set aside before the cut is kept" "$U/previous/assets/fonts/font.ttf" "old font"
check "the old binary is kept" -x "$U/previous/kobalt-pb"
same "the old version file is kept" "$U/previous/version" 0.13.0

# The power went at the very end of a swap: everything in place, the markers not yet cleared.
device cut-swap-end
stage 0.14.0 accepts
mkdir -p "$U/previous/profile"
cp "$ROOT/applications/kobalt.app" "$U/previous/kobalt.app"
: > "$U/applying"
for item in assets cacert.pem kobalt-pb version; do
    mv "$DIR/$item" "$U/previous/$item"
    mv "$U/staged/$item" "$DIR/$item"
done
rm -f "$U/staged/ready"
start book.epub
check "the new binary runs" "$(last_run)" = "0.14.0 book.epub"
new_version_in_place 0.14.0
same "the binary is told the version" "$U/result" "updated 0.14.0"
same "the old version is still kept" "$U/previous/version" 0.13.0

# The power went during a rollback, with the binary back and the rest not yet.
device cut-rollback
stage 0.14.0 fails
start book.epub
start book.epub
echo "trial 0.14.0" > "$U/reverting"
rm -rf "$DIR/kobalt-pb"
mv "$U/previous/kobalt-pb" "$DIR/kobalt-pb"
start book.epub
check "the rollback is finished and the previous binary runs" "$(last_run)" = "0.13.0 book.epub"
old_version_in_place
same "the binary is told" "$U/result" "rolled-back 0.14.0"
check "the profile went back" ! -e "$DIR/profile/config/kobalt.sqlite-wal-0.14.0"
user_data_intact

# A package that names one of the user's folders is not swapped in, whatever staged it.
device reserved
stage 0.14.0 accepts
mkdir -p "$U/staged/profile/config"
echo "from a package" > "$U/staged/profile/config/kobalt.sqlite"
start book.epub
check "the installed binary runs" "$(last_run)" = "0.13.0 book.epub"
old_version_in_place
same "the binary is told nothing was installed" "$U/result" "not-installed 0.14.0"
check "the profile is the reader's own" "$(cat "$DIR/profile/config/kobalt.sqlite")" != "from a package"
user_data_intact

# A file named update/rollback, put there over USB, brings the previous version back at the next
# start; the profile stays as it is, because the newer version has been read with since.
device manual
stage 0.14.0 accepts
start book.epub
: > "$U/rollback"
start book.epub
check "the previous binary runs" "$(last_run)" = "0.13.0 book.epub"
old_version_in_place
same "the binary is told it was asked for" "$U/result" "went-back 0.14.0"
check "the request is consumed" ! -e "$U/rollback"
check "a rollback asked for is no reason to skip the version" ! -e "$U/skip"
check "nothing of the profile was set aside" ! -e "$DIR/profile/config/backups"
: > "$U/rollback"
start book.epub
check "a second request finds nothing to go back to and starts as usual" "$(last_run)" = "0.13.0 book.epub"
check "and is consumed" ! -e "$U/rollback"

# An update over an update: the copy kept from the first swap makes room for the second.
device twice
stage 0.14.0 accepts
start book.epub
stage 0.15.0 accepts
start book.epub
check "the newest binary runs" "$(last_run)" = "0.15.0 book.epub"
new_version_in_place 0.15.0
same "the version before it is the one kept" "$U/previous/version" 0.14.0
user_data_intact

if [ "$failures" -ne 0 ]; then
    echo "$failures launcher checks failed" >&2
    exit 1
fi
echo "PASS: plain start, swap, trial, rollback with the profile, interrupted swap and rollback, reserved names, manual rollback, two updates"
