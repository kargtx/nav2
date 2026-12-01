#!/bin/sh
# ============================================================================
# open-ssh.sh - Open SSH on BMW EntryNav2 / EntryEvo (Alpine Linux / TI DRA72x)
# FSC-INDEPENDENT. Run as root ON THE HEAD UNIT, from a root console you reached
# over the board's UART debug port (U-Boot init=/bin/sh, or a getty login).
#
# It does NOT touch BMW coding/FSC. It enables sshd at the OS level and makes it
# survive reboots via OpenRC /etc/local.d, bypassing any ETHERNET_SSH gate.
#
# Line endings MUST be LF. If you edited on Windows, first run:
#   sed -i 's/\r$//' open-ssh.sh
# ============================================================================
set -u

# --- EDIT ME (optional) -----------------------------------------------------
# Paste YOUR public key to enable key-based login (recommended). Leave empty to skip.
PUBKEY=""
# Set a root password only if you don't already know one. Empty = leave unchanged.
# Community-reported EntryEvo root password is: Entry0?Evo!1
SET_ROOT_PW=""
# ---------------------------------------------------------------------------

log() { echo "[open-ssh] $*"; }

# 1) Remount rootfs read-write (stock boots read-only)
RW=0
if touch /.__rwtest 2>/dev/null; then rm -f /.__rwtest; else
  if mount -o remount,rw / 2>/dev/null; then RW=1; log "root remounted rw";
  else log "WARN: could not remount / rw"; fi
fi

# 2) Locate an SSH daemon (unit ships OpenSSH ~6.2; dropbear is a fallback)
SSHD="$(command -v sshd 2>/dev/null || true)"; [ -z "$SSHD" ] && [ -x /usr/sbin/sshd ] && SSHD=/usr/sbin/sshd
DBEAR="$(command -v dropbear 2>/dev/null || true)"
log "sshd=${SSHD:-none} dropbear=${DBEAR:-none}"

# 3) OpenSSH: host keys + permissive config for first access
if [ -n "${SSHD:-}" ]; then
  mkdir -p /etc/ssh
  if [ ! -f /etc/ssh/ssh_host_rsa_key ]; then
    ssh-keygen -A 2>/dev/null || ssh-keygen -q -t rsa -b 2048 -f /etc/ssh/ssh_host_rsa_key -N "" 2>/dev/null || true
    log "generated host keys"
  fi
  CFG=/etc/ssh/sshd_config; [ -f "$CFG" ] || : > "$CFG"
  cp "$CFG" "$CFG.bak.$(date +%s 2>/dev/null || echo bak)" 2>/dev/null || true
  # strip any gating lines, then append explicit allows
  sed -i -e '/^[#[:space:]]*PermitRootLogin/d' \
         -e '/^[#[:space:]]*PasswordAuthentication/d' \
         -e '/^[#[:space:]]*PubkeyAuthentication/d' \
         -e '/^[#[:space:]]*Port[[:space:]]/d' \
         -e '/^[#[:space:]]*ListenAddress/d' "$CFG" 2>/dev/null || true
  {
    echo ""
    echo "Port 22"
    echo "PermitRootLogin yes"
    echo "PasswordAuthentication yes"
    echo "PubkeyAuthentication yes"
  } >> "$CFG"
  log "sshd_config updated"
fi

# 4) authorized_keys (if you pasted a PUBKEY)
case "$PUBKEY" in
  ssh-*)
    mkdir -p /root/.ssh && chmod 700 /root/.ssh
    grep -qxF "$PUBKEY" /root/.ssh/authorized_keys 2>/dev/null || echo "$PUBKEY" >> /root/.ssh/authorized_keys
    chmod 600 /root/.ssh/authorized_keys
    log "authorized_keys installed" ;;
  "") : ;;
  *) log "WARN: PUBKEY set but does not look like a public key; skipped" ;;
esac

# 5) optional root password
if [ -n "$SET_ROOT_PW" ]; then
  if command -v chpasswd >/dev/null 2>&1; then echo "root:$SET_ROOT_PW" | chpasswd && log "root password set";
  else log "WARN: no chpasswd; set password manually with: passwd"; fi
fi

# 6) Persist at boot, FSC/coding-independent, via OpenRC local service
mkdir -p /etc/local.d
cat > /etc/local.d/zz-openssh.start <<'HOOK'
#!/bin/sh
# Brings SSH up on every boot regardless of ETHERNET_SSH coding / FSC.
if [ -x /usr/sbin/sshd ] || command -v sshd >/dev/null 2>&1; then
  S="$(command -v sshd 2>/dev/null || echo /usr/sbin/sshd)"
  [ -f /etc/ssh/ssh_host_rsa_key ] || ssh-keygen -A 2>/dev/null
  pgrep -f "$S" >/dev/null 2>&1 || "$S"
elif command -v dropbear >/dev/null 2>&1; then
  pgrep dropbear >/dev/null 2>&1 || dropbear -p 22
fi
exit 0
HOOK
chmod +x /etc/local.d/zz-openssh.start
# enable the local & sshd services in the default runlevel (ignore if absent)
rc-update add local default 2>/dev/null || ln -sf /etc/init.d/local /etc/runlevels/default/local 2>/dev/null || true
rc-update add sshd  default 2>/dev/null || true
log "boot hook installed (/etc/local.d/zz-openssh.start)"

# 7) Best-effort: open port 22 if a default-drop firewall is present
if command -v iptables >/dev/null 2>&1; then
  iptables -C INPUT -p tcp --dport 22 -j ACCEPT 2>/dev/null || iptables -I INPUT -p tcp --dport 22 -j ACCEPT 2>/dev/null || true
fi

# 8) Start it now (so you don't have to reboot to test)
/etc/local.d/zz-openssh.start 2>/dev/null || true
sleep 1
if command -v netstat >/dev/null 2>&1; then netstat -ltn 2>/dev/null | grep -q ':22 ' && log "port 22 is LISTENING"; fi

# 9) Flush & restore read-only
sync
[ "$RW" = 1 ] && mount -o remount,ro / 2>/dev/null || true

log "done. Connect with:"
log "  ssh -o HostKeyAlgorithms=+ssh-rsa root@169.254.1.0   (scp: add -O)"
