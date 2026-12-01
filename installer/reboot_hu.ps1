<#
.SYNOPSIS
    Reboots the BMW EntryEvo head unit over SSH.
#>
param(
    [string]$TargetHost = '192.168.16.100',
    [string]$User = 'root',
    [int]$Port = 22,
    [string]$KeyPath = '',
    [switch]$DryRun
)

$ErrorActionPreference = 'Stop'

$sshCmd = Get-Command 'ssh.exe' -ErrorAction SilentlyContinue
if (-not $sshCmd) {
    Write-Error 'OpenSSH ssh.exe not found in PATH.'
    exit 2
}

$sshOpts = @('-p', "$Port", '-o', 'ConnectTimeout=5')
if (-not [string]::IsNullOrEmpty($KeyPath)) {
    $sshOpts += @('-i', $KeyPath, '-o', 'BatchMode=yes')
}
$remote = "${User}@${TargetHost}"
$remoteCmd = 'sync; /sbin/reboot || systemctl reboot'

if ($DryRun) {
    Write-Output "DRYRUN: ssh $($sshOpts -join ' ') $remote `"$remoteCmd`""
    exit 0
}

Write-Output "Sending reboot command to $remote ..."
& $sshCmd.Source @sshOpts $remote $remoteCmd
if ($LASTEXITCODE -eq 0 -or $LASTEXITCODE -eq 255) {
    # SSH often exits 255 when remote drops connection during reboot
    Write-Output 'Reboot command sent. Wait ~20-30 seconds for iDrive to restart.'
    exit 0
}
exit $LASTEXITCODE
