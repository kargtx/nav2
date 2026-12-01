#!/bin/sh
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Safe atomic installer for CarPlay EntryNav2 (BusyBox 1.21 compatible, mirrors AA-EntryNav/tools/setup.sh).
#
#   sh setup.sh check
#   sh setup.sh install
#   sh setup.sh status
#   sh setup.sh tidy
#   sh setup.sh uninstall [--purge]

PATH=/usr/sbin:/usr/bin:/sbin:/bin
export PATH
umask 022

CP=/opt/cp
PLUGINS=/opt/hmi/data/ro/Plugins
PLUGIN=$PLUGINS/CPEntryNav
CP_NEW=/opt/.cp-entrynav-cp.new
CP_OLD=/opt/.cp-entrynav-cp.old
PLUGIN_NEW=/opt/.cp-entrynav-plugin.new
PLUGIN_OLD=/opt/.cp-entrynav-plugin.old
DATA=/var/local/data/CP
MARK=.installed-by-cp-entrynav
LOG=/tmp/cp-entrynav-setup.log
MARGIN_KB=16384

STOPS=0
WARNS=0

say() {
    printf '%s\n' "$*" 2>/dev/null
    printf '%s\n' "$*" >>"$LOG" 2>/dev/null
}
ok() { say "  ok    $*"; }
warn() { say "  warn  $*"; WARNS=$((WARNS + 1)); }
stop() { say "  STOP  $*"; STOPS=$((STOPS + 1)); }

root_options() {
    _opts=
    while read -r _dev _mnt _type _o _rest; do
        if [ "$_mnt" = / ]; then
            _opts=$_o
        fi
    done </proc/mounts
    printf '%s\n' "$_opts"
}

root_read_only() {
    case ,$(root_options), in
        *,ro,*) return 0 ;;
    esac
    return 1
}

cp_running() {
    [ -n "$(pidof cp-trial cp-entrynav 2>/dev/null)" ]
}

check_all() {
    STOPS=0
    WARNS=0
    if [ "$(id -u 2>/dev/null)" != 0 ]; then
        stop "run as root"
    else
        ok "running as root"
    fi
    if [ -r /proc/mounts ] && root_read_only; then
        ok "system partition read-only"
    elif [ -r /proc/mounts ]; then
        stop "system partition is writable: reboot first"
    fi
    if cp_running; then
        stop "CarPlay is running: stop it from iDrive first"
    fi
    if [ -f MD5SUMS ]; then
        if md5sum -c MD5SUMS >/dev/null 2>&1; then
            ok "MD5SUMS verified"
        else
            stop "MD5SUMS mismatch"
        fi
    fi
    if [ ! -d /opt/hmi/data/ro ]; then
        stop "/opt/hmi/data/ro absent: not EntryNav2"
    else
        ok "EntryNav2 HMI directory present"
    fi
    for d in "$CP" "$PLUGIN"; do
        if [ -e "$d" ] && [ ! -f "$d/$MARK" ]; then
            stop "$d exists and was not installed by cp-entrynav"
        fi
    done
    free_kb=$(df -k / 2>/dev/null | tail -n 1 | awk '{print $(NF-2)}')
    if [ -n "$free_kb" ] && [ "$free_kb" -ge "$MARGIN_KB" ] 2>/dev/null; then
        ok "free space: ${free_kb} KiB"
    else
        warn "unable to verify >= ${MARGIN_KB} KiB free space"
    fi
    if [ -x opt/cp/cp-trial ]; then
        if LD_LIBRARY_PATH=/usr/local/lib:/opt/hmi/lib:/usr/lib:/lib ./opt/cp/cp-trial --compat; then
            ok "cp-trial --compat passed"
        else
            stop "cp-trial --compat failed"
        fi
    fi
}

do_install() {
    check_all
    if [ "$STOPS" -gt 0 ]; then
        say "STOP: $STOPS blocking issue(s), nothing written."
        exit 1
    fi
    mkdir -p "$DATA"
    touch "$DATA/maintenance"
    mount -o remount,rw / || { say "STOP: remount rw failed"; exit 1; }
    trap 'mount -o remount,ro / 2>/dev/null || true' EXIT INT TERM HUP

    rm -rf "$CP_NEW" "$PLUGIN_NEW"
    mkdir -p "$CP_NEW" "$PLUGIN_NEW" "$PLUGINS"
    cp -a opt/cp/* "$CP_NEW/"
    cp -a opt/hmi/data/ro/Plugins/CPEntryNav/* "$PLUGIN_NEW/"
    touch "$CP_NEW/$MARK" "$PLUGIN_NEW/$MARK"
    chmod 755 "$CP_NEW/cp-entrynav" "$CP_NEW/cp-trial" "$CP_NEW/setup.sh" 2>/dev/null || true
    chmod 755 "$PLUGIN_NEW/libCPEntryNav.so" 2>/dev/null || true

    [ -d "$CP" ] && mv "$CP" "$CP_OLD"
    mv "$CP_NEW" "$CP"
    [ -d "$PLUGIN" ] && mv "$PLUGIN" "$PLUGIN_OLD"
    mv "$PLUGIN_NEW" "$PLUGIN"
    rm -rf "$CP_OLD" "$PLUGIN_OLD" 2>/dev/null || true

    sync
    mount -o remount,ro /
    trap - EXIT INT TERM HUP
    ok "Installed CarPlay (USB). Reboot or restart HMI: killall -9 hmi"
}

do_status() {
    say "=== cp-entrynav status ==="
    if [ -f "$CP/VERSION" ]; then
        say "version: $(cat "$CP/VERSION")"
    else
        say "version: not installed"
    fi
    if cp_running; then say "service: running"; else say "service: stopped"; fi
    if root_read_only; then say "rootfs: read-only"; else say "rootfs: writable"; fi
}

do_tidy() {
    mount -o remount,rw / || exit 1
    rm -rf "$CP_NEW" "$CP_OLD" "$PLUGIN_NEW" "$PLUGIN_OLD"
    sync
    mount -o remount,ro /
    ok "tidy complete"
}

do_uninstall() {
    purge=0
    [ "${1:-}" = "--purge" ] && purge=1
    if cp_running; then
        stop "CarPlay is running: stop it first"
        exit 1
    fi
    mount -o remount,rw / || exit 1
    trap 'mount -o remount,ro / 2>/dev/null || true' EXIT INT TERM HUP
    [ -f "$PLUGIN/$MARK" ] && mv "$PLUGIN" "$PLUGIN_OLD"
    [ -f "$CP/$MARK" ] && mv "$CP" "$CP_OLD"
    rm -rf "$PLUGIN_OLD" "$CP_OLD" 2>/dev/null || true
    [ "$purge" = 1 ] && rm -rf "$DATA"
    sync
    mount -o remount,ro /
    trap - EXIT INT TERM HUP
    ok "Uninstalled CarPlay (USB). Reboot or run: killall -9 hmi"
}

case "${1:-}" in
    check) check_all; [ "$STOPS" -eq 0 ] ;;
    install) do_install ;;
    status) do_status ;;
    tidy) do_tidy ;;
    uninstall) do_uninstall "${2:-}" ;;
    *) say "Usage: sh setup.sh {check|install|status|tidy|uninstall [--purge]}"; exit 2 ;;
esac
