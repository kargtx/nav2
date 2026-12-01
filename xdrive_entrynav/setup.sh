#!/bin/sh
# ==============================================================================
# sxDrive Control Installer for BMW EntryNav2 (F-Series & G-Series)
# Compliant with CallMeLewis/AA-EntryNav & ID6 safe atomic installer standards.
# Works with BusyBox 1.21 on Alpine Linux (TI DRA72x Cortex-A15).
#
# Commands:
#   sh setup.sh check        Verifies requirements and checksums; writes nothing
#   sh setup.sh install      Runs checks, then performs atomic installation
#   sh setup.sh status       Reports current installation state
#   sh setup.sh uninstall    Removes sxDrive app and plugin, restores read-only state
# ==============================================================================

PATH=/usr/sbin:/usr/bin:/sbin:/bin
export PATH
umask 022

XDRIVE=/opt/xdrive
PLUGINS=/opt/hmi/data/ro/Plugins

# Detect plugin name from staging dir (during check/install) or installed dir (status/uninstall)
if [ -d "opt/hmi/data/ro/Plugins/SXDriveF" ]; then
    PLUGIN_NAME="SXDriveF"
elif [ -d "opt/hmi/data/ro/Plugins/SXDriveG" ]; then
    PLUGIN_NAME="SXDriveG"
elif [ -d "opt/hmi/data/ro/Plugins/XDriveG" ]; then
    PLUGIN_NAME="XDriveG"
elif [ -d "$PLUGINS/SXDriveF" ]; then
    PLUGIN_NAME="SXDriveF"
elif [ -d "$PLUGINS/SXDriveG" ]; then
    PLUGIN_NAME="SXDriveG"
elif [ -d "$PLUGINS/XDriveG" ]; then
    PLUGIN_NAME="XDriveG"
else
    PLUGIN_NAME="SXDriveG"
fi

PLUGIN=$PLUGINS/$PLUGIN_NAME

XDRIVE_NEW=/opt/.xdrive.new
XDRIVE_OLD=/opt/.xdrive.old
PLUGIN_NEW=/opt/.xdrive-plugin.new
PLUGIN_OLD=/opt/.xdrive-plugin.old

DATA=/var/local/data/xdrive
LOG=/tmp/xdrive-setup.log
MARK=.installed-by-xdrive-entrynav
MARGIN_KB=8192

STOPS=0
WARNS=0
WRITABLE=0

say() {
    printf '%s\n' "$*" 2>/dev/null
    printf '%s\n' "$*" >>"$LOG" 2>/dev/null
}
ok() { say "  ok    $*"; }
info() { say "  info  $*"; }
warn() {
    say "  warn  $*"
    WARNS=$((WARNS + 1))
}
stop() {
    say "  STOP  $*"
    STOPS=$((STOPS + 1))
}

restore_ro() {
    if [ "$WRITABLE" -eq 1 ]; then
        sync
        say "Remounting system partition read-only..."
        mount -o remount,ro / >/dev/null 2>&1 || true
        sync
        WRITABLE=0
    fi
}

cleanup_on_fail() {
    rm -rf "$XDRIVE_NEW" "$PLUGIN_NEW" 2>/dev/null || true
    restore_ro
}

check_environment() {
    say "--- Checking Environment ---"
    if [ "$(id -u)" != "0" ]; then
        stop "Must be run as root"
    else
        ok "Running as root"
    fi

    for cmd in cat chmod cp df grep id ls md5sum mkdir mount mv rm sync; do
        if ! command -v "$cmd" >/dev/null 2>&1; then
            stop "Required BusyBox command '$cmd' missing"
        fi
    done
    ok "Core system commands present"

    if [ -f MD5SUMS ]; then
        if md5sum -c MD5SUMS >/dev/null 2>&1; then
            ok "MD5 checksums verified"
        else
            stop "Release archive files corrupted (MD5 mismatch)"
        fi
    else
        warn "MD5SUMS not found in current directory"
    fi

    # Check root filesystem free space
    free_kb=$(df -k / | awk 'NR>1 {print $4}')
    if [ -n "$free_kb" ] && [ "$free_kb" -gt "$MARGIN_KB" ]; then
        ok "Disk space available: ${free_kb} KB (needed > ${MARGIN_KB} KB)"
    else
        stop "Not enough free space on root partition (${free_kb} KB)"
    fi

    # Check data partition writeability
    if mkdir -p "$DATA" 2>/dev/null && touch "$DATA/.test" 2>/dev/null; then
        rm -f "$DATA/.test"
        ok "Data partition /var/local is writable"
    else
        warn "Data partition /var/local is not writable"
    fi
}

do_install() {
    check_environment
    if [ "$STOPS" -gt 0 ]; then
        say ""
        say "Installation blocked due to $STOPS error(s). Nothing written."
        exit 1
    fi

    say ""
    say "--- Installing sxDrive Control ($PLUGIN_NAME) for EntryNav2 ---"

    say "Remounting system partition read-write..."
    mount -o remount,rw / || { stop "Failed to remount / as rw"; exit 1; }
    WRITABLE=1
    trap cleanup_on_fail EXIT INT TERM HUP

    # Stage files in temporary hidden directories on the same partition (now writable)
    rm -rf "$XDRIVE_NEW" "$PLUGIN_NEW"
    mkdir -p "$XDRIVE_NEW" "$PLUGIN_NEW" || { stop "Failed to create staging directories in /opt"; exit 1; }

    if [ -d "opt/xdrive" ]; then
        cp -a opt/xdrive/* "$XDRIVE_NEW/" || { stop "Failed to copy opt/xdrive files"; exit 1; }
    fi
    if [ ! -f "$XDRIVE_NEW/setup.sh" ] && [ -f "setup.sh" ]; then
        cp setup.sh "$XDRIVE_NEW/setup.sh" || { stop "Failed to copy setup.sh"; exit 1; }
    fi

    if [ -d "opt/hmi/data/ro/Plugins/$PLUGIN_NAME" ]; then
        cp -a "opt/hmi/data/ro/Plugins/$PLUGIN_NAME"/* "$PLUGIN_NEW/" || { stop "Failed to copy plugin files"; exit 1; }
    else
        stop "Plugin directory opt/hmi/data/ro/Plugins/$PLUGIN_NAME missing in archive"
        exit 1
    fi

    touch "$XDRIVE_NEW/$MARK"
    touch "$PLUGIN_NEW/$MARK"
    chmod 755 "$XDRIVE_NEW/setup.sh" 2>/dev/null || true
    chmod 755 "$XDRIVE_NEW/bin/xdrive_cli" 2>/dev/null || true
    chmod 755 "$PLUGIN_NEW/lib"*.so 2>/dev/null || true
    chmod 755 "$PLUGIN_NEW/"*.so 2>/dev/null || true

    # Atomic directory swaps
    if [ -d "$XDRIVE" ]; then
        rm -rf "$XDRIVE_OLD" 2>/dev/null || true
        mv "$XDRIVE" "$XDRIVE_OLD" || { stop "Failed to move existing $XDRIVE"; exit 1; }
    fi
    mv "$XDRIVE_NEW" "$XDRIVE" || { stop "Failed to activate $XDRIVE"; exit 1; }

    mkdir -p "$PLUGINS"
    # Remove any other variant (SXDriveF / SXDriveG / XDriveG) installed by us to keep menu clean
    for other in SXDriveF SXDriveG XDriveG; do
        if [ "$other" != "$PLUGIN_NAME" ] && [ -f "$PLUGINS/$other/$MARK" ]; then
            rm -rf "$PLUGINS/$other" 2>/dev/null || true
        fi
    done

    if [ -d "$PLUGIN" ]; then
        rm -rf "$PLUGIN_OLD" 2>/dev/null || true
        mv "$PLUGIN" "$PLUGIN_OLD" || { stop "Failed to move existing $PLUGIN"; exit 1; }
    fi
    mv "$PLUGIN_NEW" "$PLUGIN" || { stop "Failed to activate $PLUGIN"; exit 1; }

    rm -rf "$XDRIVE_OLD" "$PLUGIN_OLD" 2>/dev/null || true

    trap - EXIT INT TERM HUP
    restore_ro

    ok "Installation complete! Plugin $PLUGIN_NAME (sxDrive) will appear under My Vehicle / Apps after restarting iDrive."
    info "To restart iDrive: hold volume knob for 25 seconds or execute: killall -9 hmi"
}

do_status() {
    say "--- sxDrive Status ---"
    found_plugin=0
    for name in SXDriveF SXDriveG XDriveG; do
        if [ -d "$PLUGINS/$name" ] && [ -f "$PLUGINS/$name/$name.manifest" ]; then
            ok "HMI Plugin $name installed at $PLUGINS/$name"
            found_plugin=1
        fi
    done
    if [ "$found_plugin" -eq 0 ]; then
        warn "HMI Plugin NOT found in $PLUGINS"
    fi

    if [ -x "$XDRIVE/bin/xdrive_cli" ]; then
        ok "Core CLI/Daemon installed at $XDRIVE/bin/xdrive_cli"
        if [ -f "$XDRIVE/VERSION" ]; then
            info "Version: $(cat "$XDRIVE/VERSION")"
        fi
    else
        warn "CLI binary NOT found at $XDRIVE/bin/xdrive_cli"
    fi
}

do_uninstall() {
    say "--- Uninstalling sxDrive ---"
    has_mark=0
    if [ -f "$XDRIVE/$MARK" ]; then
        has_mark=1
    fi
    for name in SXDriveF SXDriveG XDriveG; do
        if [ -f "$PLUGINS/$name/$MARK" ]; then
            has_mark=1
        fi
    done

    if [ "$has_mark" -eq 0 ]; then
        stop "Safety check failed: missing $MARK marker. Refusing to delete unknown folders."
        exit 1
    fi

    say "Remounting system partition read-write..."
    mount -o remount,rw / || { stop "Failed to remount / as rw"; exit 1; }
    WRITABLE=1
    trap restore_ro EXIT INT TERM HUP

    if [ -f "$XDRIVE/$MARK" ]; then
        rm -rf "$XDRIVE"
    fi
    for name in SXDriveF SXDriveG XDriveG; do
        if [ -f "$PLUGINS/$name/$MARK" ]; then
            rm -rf "$PLUGINS/$name"
        fi
    done

    trap - EXIT INT TERM HUP
    restore_ro

    ok "sxDrive Control successfully uninstalled."
}

case "$1" in
    check)
        check_environment
        ;;
    install)
        do_install
        ;;
    status)
        do_status
        ;;
    uninstall)
        do_uninstall
        ;;
    *)
        say "Usage: sh setup.sh {check|install|status|uninstall}"
        exit 1
        ;;
esac
