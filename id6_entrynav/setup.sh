#!/bin/sh
# ==============================================================================
# ID6 Apps (FaultCodes & BoostDeck) Safe Atomic Installer for BMW EntryNav2
# Target: Alpine Linux / BusyBox 1.21 (TI DRA72x Cortex-A15 armhf)
#
# Usage:
#   sh setup.sh check
#   sh setup.sh install [faultcodes] [boostdeck]   (default: both if present)
#   sh setup.sh uninstall [faultcodes|boostdeck|all]
#   sh setup.sh status
# ==============================================================================

PATH=/usr/sbin:/usr/bin:/sbin:/bin
export PATH
umask 022

APPS_DIR=/opt/entrynav_apps
PLUGINS_DIR=/opt/hmi/data/ro/Plugins
MARK=.installed-by-id6-entrynav2
MARGIN_KB=6144
WRITABLE=0

say() { printf '%s\n' "$*"; }
ok()  { say "  ok    $*"; }
err() { say "  ERR   $*"; }

restore_ro() {
    if [ "$WRITABLE" -eq 1 ]; then
        sync
        mount -o remount,ro / >/dev/null 2>&1 || true
        sync
        WRITABLE=0
    fi
}

check_env() {
    if [ "$(id -u)" != "0" ]; then
        err "Must be run as root"
        return 1
    fi
    arch=$(uname -m 2>/dev/null)
    say "Architecture: $arch"
    if [ ! -d "$PLUGINS_DIR" ]; then
        err "HMI Plugins directory not found: $PLUGINS_DIR (not an EntryNav2 system?)"
        return 1
    fi
    free_kb=$(df -k / | awk 'NR>1 {print $4}')
    say "Free space on /: ${free_kb} KB"
    if [ -n "$free_kb" ] && [ "$free_kb" -lt "$MARGIN_KB" ]; then
        err "Not enough free space on / (need ${MARGIN_KB} KB)"
        return 1
    fi
    if [ -f MD5SUMS ]; then
        if ! md5sum -c MD5SUMS >/dev/null 2>&1; then
            err "MD5SUMS verification failed"
            return 1
        fi
        ok "MD5SUMS verified"
    fi
    return 0
}

install_one_plugin() {
    name="$1"
    src="opt/hmi/data/ro/Plugins/$name"
    dst="$PLUGINS_DIR/$name"
    new="$PLUGINS_DIR/.${name}.new"
    old="$PLUGINS_DIR/.${name}.old"

    if [ ! -d "$src" ]; then
        err "Plugin payload missing: $src"
        return 1
    fi
    rm -rf "$new" "$old"
    mkdir -p "$new" || return 1
    cp -a "$src"/* "$new/" || return 1
    touch "$new/$MARK"
    chmod 755 "$new/lib"*.so 2>/dev/null || true

    if [ -d "$dst" ]; then
        mv "$dst" "$old" || return 1
    fi
    mv "$new" "$dst" || return 1
    rm -rf "$old"
    ok "Installed plugin $name -> $dst"
    return 0
}

do_install() {
    shift
    targets="$*"
    if [ -z "$targets" ]; then
        targets=""
        [ -d "opt/hmi/data/ro/Plugins/FaultCodes" ] && targets="$targets faultcodes"
        [ -d "opt/hmi/data/ro/Plugins/BoostDeck" ] && targets="$targets boostdeck"
    fi

    check_env || exit 1

    say "Remounting / as rw..."
    mount -o remount,rw / || { err "Failed to remount / as rw"; exit 1; }
    WRITABLE=1
    trap restore_ro EXIT INT TERM HUP

    # Install daemon
    if [ -f "opt/entrynav_apps/bin/entrynav_diagd" ]; then
        new_apps="/opt/.entrynav_apps.new"
        old_apps="/opt/.entrynav_apps.old"
        rm -rf "$new_apps" "$old_apps"
        mkdir -p "$new_apps/bin"
        cp -a opt/entrynav_apps/bin/entrynav_diagd "$new_apps/bin/entrynav_diagd" || exit 1
        chmod 755 "$new_apps/bin/entrynav_diagd"
        cp -a setup.sh "$new_apps/setup.sh" 2>/dev/null || true
        touch "$new_apps/$MARK"
        if [ -d "$APPS_DIR" ]; then
            mv "$APPS_DIR" "$old_apps" || exit 1
        fi
        mv "$new_apps" "$APPS_DIR" || exit 1
        rm -rf "$old_apps"
        ok "Installed diagnostic daemon -> $APPS_DIR/bin/entrynav_diagd"
    fi

    for t in $targets; do
        case "$t" in
            faultcodes|FaultCodes) install_one_plugin "FaultCodes" || exit 1 ;;
            boostdeck|BoostDeck)   install_one_plugin "BoostDeck" || exit 1 ;;
            *) err "Unknown target: $t" ;;
        esac
    done

    trap - EXIT INT TERM HUP
    restore_ro
    ok "Installation complete! Restart iDrive (hold volume knob 25s or reboot HU)."
}

do_uninstall() {
    shift
    target="$1"
    [ -z "$target" ] && target="all"

    if [ "$(id -u)" != "0" ]; then
        err "Must be run as root"
        exit 1
    fi

    mount -o remount,rw / || { err "Failed to remount / as rw"; exit 1; }
    WRITABLE=1
    trap restore_ro EXIT INT TERM HUP

    if [ "$target" = "all" ] || [ "$target" = "faultcodes" ] || [ "$target" = "FaultCodes" ]; then
        if [ -f "$PLUGINS_DIR/FaultCodes/$MARK" ]; then
            rm -rf "$PLUGINS_DIR/FaultCodes"
            ok "Removed FaultCodes"
        fi
    fi
    if [ "$target" = "all" ] || [ "$target" = "boostdeck" ] || [ "$target" = "BoostDeck" ]; then
        if [ -f "$PLUGINS_DIR/BoostDeck/$MARK" ]; then
            rm -rf "$PLUGINS_DIR/BoostDeck"
            ok "Removed BoostDeck"
        fi
    fi
    if [ "$target" = "all" ]; then
        if [ ! -d "$PLUGINS_DIR/FaultCodes" ] && [ ! -d "$PLUGINS_DIR/BoostDeck" ] && [ -f "$APPS_DIR/$MARK" ]; then
            rm -rf "$APPS_DIR"
            ok "Removed entrynav_diagd"
        fi
    fi

    trap - EXIT INT TERM HUP
    restore_ro
    ok "Uninstall finished."
}

do_status() {
    say "=== EntryNav2 ID6 Apps Status ==="
    [ -x "$APPS_DIR/bin/entrynav_diagd" ] && ok "Daemon present" || say "  miss  Daemon not installed"
    [ -f "$PLUGINS_DIR/FaultCodes/FaultCodes.manifest" ] && ok "FaultCodes installed" || say "  miss  FaultCodes not installed"
    [ -f "$PLUGINS_DIR/BoostDeck/BoostDeck.manifest" ] && ok "BoostDeck installed" || say "  miss  BoostDeck not installed"
}

case "$1" in
    check)     check_env ;;
    install)   do_install "$@" ;;
    uninstall) do_uninstall "$@" ;;
    status)    do_status ;;
    *)         say "Usage: sh setup.sh {check|install|uninstall|status}"; exit 1 ;;
esac
