# Windows SSH Installer for `sxDrive` (`SXDriveG`)

`install_sxdrive.ps1` (and its CMD wrapper `install_sxdrive.cmd`) deploys, verifies, configures, and removes the `sxDrive` HMI menu plugin on a BMW EntryEvo (`xse-j6-apn-entryevo`) head unit over OpenSSH.

## Prerequisites
- Windows 10/11 with built-in OpenSSH (`ssh.exe`, `scp.exe`), `tar.exe`, and PowerShell 5.1+.
- Ethernet/ENET connection to EntryEvo `vbr0` (default `192.168.11.11`, SSH port `22`, `root`).
- `/run/backdoor` active on the head unit (`shadow-odp.service` + `/etc/firewall/sshd.rules` permit TCP port `22` only when `/run/backdoor` exists).
- Compiled ARMhf target binaries (`libSXDriveG.so`, `sxdrive-worker`, `ena-gateway`) placed in `sxdrive/build-armhf/` and packaged via `python sxdrive/package_sxdrive.py` prior to live car deployment.

## Architecture & Target Safety Rules
1. **`/var/local` is `noexec`**: `install_sxdrive.ps1` stages the `.tar.gz` archive exclusively in `/tmp/sxdrive-release.tar.gz` and unpacks to `/tmp/sxdrive-stage/` (`tmpfs`), never copying or executing binaries from `/var/local`.
2. **Read-Only Rootfs (`/` `ro` -> `rw` -> `ro`)**: `setup.sh` checks that `/` is mounted `ro` before changes, swaps `/opt/.entrynav-sxdrive.new` atomically into `/opt/hmi/data/ro/Plugins/SXDriveG`, installs `/etc/firewall/entrynav-sxdrive.rules`, and restores `/` to `ro` via `trap end_write EXIT`.
3. **R4 `UNCONFIGURED_ECU_PROFILE` Guard**: No VTG/LMV ECU addresses or UDS bytes are shipped. Non-executable runtime config lives at `/var/local/data/EntryNavApps/sxdrive-profile.conf` (`PROFILE_ENABLED=0` by default). Until a user populates verified parameters for their vehicle, `sxdrive-worker` exits with `UNCONFIGURED_ECU_PROFILE` without opening any socket.

## Parameters
| Parameter | Default | Description |
|---|---|---|
| `-TargetHost` | `'192.168.11.11'` | EntryEvo SSH IP address |
| `-User` | `'root'` | SSH username |
| `-Port` | `22` | SSH TCP port |
| `-Action` | `'check'` | One of `check`, `install`, `uninstall`, `status`, `gateway` |
| `-KeyPath` | `''` | Optional OpenSSH private key path |
| `-DryRun` | `$false` | Print execution plan without network or filesystem writes |
| `-MockRoot` | `''` | Simulated EntryEvo root directory for offline lifecycle testing |
| `-GatewayIp` | `''` | Gateway IPv4 for `-Action gateway` (`169.254.1..254.x` or RFC1918 private) |
| `-Purge` | `$false` | With `-Action uninstall`, also removes `sxdrive-profile.conf` |

## Usage Examples

### 1. Dry-Run (zero side effects)
```powershell
.\installer\install_sxdrive.ps1 -Action install -DryRun
```

### 2. MockRoot Offline Test
```powershell
.\installer\install_sxdrive.ps1 -Action check -MockRoot C:\path\to\mock_rootfs
.\installer\install_sxdrive.ps1 -Action install -MockRoot C:\path\to\mock_rootfs
.\installer\install_sxdrive.ps1 -Action gateway -GatewayIp 192.168.16.101 -MockRoot C:\path\to\mock_rootfs
.\installer\install_sxdrive.ps1 -Action status -MockRoot C:\path\to\mock_rootfs
.\installer\install_sxdrive.ps1 -Action uninstall -MockRoot C:\path\to\mock_rootfs
```

### 3. Live Deployment via CMD or PowerShell
```bat
installer\install_sxdrive.cmd -TargetHost 192.168.11.11 -Action check
installer\install_sxdrive.cmd -TargetHost 192.168.11.11 -Action install
installer\install_sxdrive.cmd -TargetHost 192.168.11.11 -Action status
```
