#!/bin/sh
# PocketBook launcher for Kobalt. Lives in /mnt/ext1/applications/ and /mnt/ext1/system/bin/; the
# firmware passes the book path as the first argument when a file is opened with it.
#
# It is also the installing half of the updater (doc/pocketbook-notes.md, "Updates from inside
# the reader"). The binary downloads and unpacks an update into applications/kobalt/update/staged/
# and cannot replace itself while it runs; this script runs before it on every start, so it
# swaps the staged files in, counts the starts of the new version until the binary reports its
# first page, and puts the previous version back when that page does not come. Everything in
# update/ is named in platforms/pocketbook/update/stage.h; the storage is FAT, so every step is
# one rename or a copy that a marker file lets the next start finish or undo.
#
# All of it is inside functions and the last line calls main: the shell has then read the whole
# file before it runs anything, and an update replaces this file while it runs.

log() {
    echo "launcher: $*" >> "$DIR/kobalt.log"
}

first_line() {
    [ -f "$1" ] && head -n 1 "$1" | tr -d '\r\n'
}

# What a user keeps in applications/kobalt/, and Kobalt's own files there: never part of a
# package, so never moved or removed here, whatever staged/ or previous/ may hold.
kept_name() {
    case "$1" in
    profile | dictionaries | fonts | plugins | plugin-data | screensaver | wallpapers | update) return 0 ;;
    kobalt.log | open.cfg | bootlogo.bmp | assets-verified.json) return 0 ;;
    esac
    return 1
}

# One of the two copies of this script, replaced by rename so that the copy is whole or absent.
put_launcher() {
    [ -d "${2%/*}" ] || return 0
    cp -f "$1" "$2.new" && mv -f "$2.new" "$2"
}

# Swaps the staged package in. Resumed by the next start when the power goes in the middle:
# update/applying says a swap began, and each entry is then either still in staged/ or in place.
apply_update() {
    version=$(first_line "$S/ready")
    [ -n "$version" ] || version=$(first_line "$DIR/version")
    # Before anything moves: a package holds none of the user's folders.
    for path in "$S"/*; do
        kept_name "${path##*/}" && return 1
    done
    if [ ! -f "$U/applying" ]; then
        # A new swap. What the swap before it kept goes first: the install is whole right now.
        rm -rf "$P"
        [ -e "$P" ] && return 1
        mkdir -p "$P/profile.tmp" || return 1
        # For a rollback: this script, and the profile's files as this version wrote them (a
        # newer version may rewrite them in a form this one cannot read).
        cp -f "$0" "$P/kobalt.app" || return 1
        for file in "$DIR/profile/config"/*; do
            [ -f "$file" ] || continue
            cp -f "$file" "$P/profile.tmp/" || return 1
        done
        mv "$P/profile.tmp" "$P/profile" || return 1
        sync
        : > "$U/applying" || return 1
        log "update $version: swapping in"
    else
        log "update $version: finishing an interrupted swap"
    fi
    for path in "$S"/*; do
        [ -e "$path" ] || continue
        item=${path##*/}
        case "$item" in ready | kobalt.app) continue ;; esac
        kept_name "$item" && return 1
        if [ -e "$DIR/$item" ]; then
            # Nothing of this swap is in previous/ under that name yet, or the entry would not
            # be in both other places.
            [ -e "$P/$item" ] && return 1
            mv "$DIR/$item" "$P/$item" || return 1
        fi
        mv "$path" "$DIR/$item" || return 1
    done
    if [ -f "$S/kobalt.app" ]; then
        put_launcher "$S/kobalt.app" "$ROOT/applications/kobalt.app" || return 1
        put_launcher "$S/kobalt.app" "$ROOT/system/bin/kobalt.app" || return 1
    fi
    # On trial from here: the binary removes the file when it shows its first page.
    echo 0 > "$U/trial" || return 1
    echo "updated $version" > "$U/result"
    rm -f "$U/skip" "$U/rollback"
    rm -f "$S/ready" || return 1
    rm -f "$U/applying" || return 1
    rm -rf "$S"
    sync
    log "update $version: in place, on trial"
    return 0
}

# Puts back what the last swap replaced. $1 is why: "trial" (the new version did not show a page
# in two starts; the profile's files go back too, as they were before it ran), "failed" (the
# swap itself could not finish; $2 is the version it was bringing) or "manual" (update/rollback
# was put there by hand). Resumed by the next start like the swap: update/reverting holds the
# reason and the version taken out.
restore_previous() {
    if [ ! -f "$U/reverting" ]; then
        echo "$1 ${2:-$(first_line "$DIR/version")}" > "$U/reverting" || return 1
        sync
    fi
    set -- $(first_line "$U/reverting")
    why=$1
    out=$2
    log "update $out: putting the previous version back ($why)"
    # Nothing staged survives this: the next start must not swap the same files in again.
    rm -f "$S/ready"
    rm -rf "$S"
    rm -f "$U/applying"
    for path in "$P"/*; do
        [ -e "$path" ] || continue
        item=${path##*/}
        case "$item" in kobalt.app | profile.tmp | profile.restored) continue ;; esac
        kept_name "$item" && continue
        rm -rf "$DIR/$item"
        [ -e "$DIR/$item" ] && return 1
        mv "$path" "$DIR/$item" || return 1
    done
    if [ -f "$P/kobalt.app" ]; then
        put_launcher "$P/kobalt.app" "$ROOT/applications/kobalt.app" || return 1
        put_launcher "$P/kobalt.app" "$ROOT/system/bin/kobalt.app" || return 1
    fi
    if [ "$why" = trial ] && [ -d "$P/profile" ] && [ ! -f "$P/profile.restored" ]; then
        # What the version taken out left is kept beside Kobalt's own backups, not deleted.
        aside="$DIR/profile/config/backups/update-${out:-unknown}"
        mkdir -p "$aside" || return 1
        for file in "$DIR/profile/config"/*; do
            [ -f "$file" ] || continue
            mv -f "$file" "$aside/" || return 1
        done
        for file in "$P/profile"/*; do
            [ -f "$file" ] || continue
            cp -f "$file" "$DIR/profile/config/" || return 1
        done
        sync
        : > "$P/profile.restored"
    fi
    # For the binary's first page: a version that did not show a page, a swap that could not
    # finish, or a rollback that was asked for.
    case "$why" in
    manual) echo "went-back $out" > "$U/result" ;;
    failed) echo "not-installed $out" > "$U/result" ;;
    *) echo "rolled-back $out" > "$U/result" ;;
    esac
    # Not offered unasked again; a manual check still offers it.
    [ "$why" = manual ] || echo "$out" > "$U/skip"
    rm -f "$U/trial" "$U/rollback"
    rm -rf "$P"
    rm -f "$U/reverting" || return 1
    sync
    log "update $out: previous version is back"
    return 0
}

main() {
    # KOBALT_PB_ROOT: the storage's mount point, for the launcher's test.
    ROOT=${KOBALT_PB_ROOT:-/mnt/ext1}
    DIR=$ROOT/applications/kobalt
    U=$DIR/update
    S=$U/staged
    P=$U/previous
    echo "launcher: $(date) pid $$ cwd $(pwd) argv: $0 $*" >> "$DIR/kobalt.log"

    swapped=
    if [ -f "$U/reverting" ]; then
        restore_previous resume || log "update: the previous version could not be put back"
    elif [ -f "$U/applying" ] || [ -f "$S/ready" ]; then
        if apply_update; then
            swapped=1
        else
            log "update: the swap failed"
            restore_previous failed "$version" || log "update: the previous version could not be put back"
        fi
    elif [ -f "$U/rollback" ]; then
        if [ -d "$P" ]; then
            restore_previous manual || log "update: the previous version could not be put back"
        else
            log "update: rollback asked for, but no previous version is kept"
            rm -f "$U/rollback"
        fi
    fi
    # The launcher just swapped in may set things up differently: start over with it, once.
    if [ -n "$swapped" ] && [ -z "$KOBALT_LAUNCHER_RESTARTED" ]; then
        export KOBALT_LAUNCHER_RESTARTED=1
        exec "$0" "$@"
    fi
    # A version on trial gets two starts with a book to show its first page (the binary removes
    # update/trial then); the third start puts the previous version back instead.
    if [ -f "$U/trial" ] && [ $# -gt 0 ]; then
        case "$(tr -cd 0-9 < "$U/trial")" in
        "" | 0) echo 1 > "$U/trial" ;;
        1) echo 2 > "$U/trial" ;;
        *) restore_previous trial || log "update: the previous version could not be put back" ;;
        esac
    fi

    export GLIBC_TUNABLES="${GLIBC_TUNABLES}${GLIBC_TUNABLES:+:}glibc.rtld.execstack=2"
    export LC_ALL="en_US.UTF-8"
    export QT_QPA_PLATFORM="pbink:debug"
    # TLS roots for Kobalt's network features (dictionary downloads, sync, updates); the firmware
    # ships none Qt finds.
    export SSL_CERT_FILE="$DIR/cacert.pem"
    export SSL_CERT_DIR="$DIR"   # Qt scans this directory for *.pem root certificates
    export QT_LOGGING_RULES="qt.qpa.pbink.debug=true"
    cd "$DIR" || exit 1
    # Started from Apps without a book: open the path written in open.cfg, if any (test convenience).
    if [ $# -eq 0 ] && [ -s "$DIR/open.cfg" ]; then
        set -- "$(head -n 1 "$DIR/open.cfg" | tr -d '\r')"
    fi
    exec "$DIR/kobalt-pb" "$@" >> "$DIR/kobalt.log" 2>&1
}

main "$@"; exit $?
