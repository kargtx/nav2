<#
.SYNOPSIS
    Windows SSH/SCP installer for CarPlay-EntryNav (Wired Apple CarPlay for BMW EntryNav2).
.DESCRIPTION
    Deploys, checks, queries status, probes MFi chip, or uninstalls CarPlay-EntryNav
    on an EntryNav2 head unit over SSH (port 22, HostKeyAlgorithms=+ssh-rsa).
#>
param(
    [string]$TargetHost = '169.254.1.0',
    [string]$User = 'root',
    [int]$Port = 22,
    [ValidateSet('check', 'install', 'uninstall', 'status', 'check-mfi')]
    [string]$Action = 'install',
    [string]$KeyPath = '',
    [switch]$Purge,
    [switch]$DryRun
)

$ErrorActionPreference = 'Stop'

$RepoRoot = Split-Path -Parent $PSScriptRoot
$ArchiveCandidates = @(
    (Join-Path $RepoRoot 'carplay_entrynav\dist\carplay-entrynav-0.1.0-armhf.tar'),
    (Join-Path $RepoRoot 'android_app\app\src\main\assets\carplay-entrynav-0.1.0-armhf.tar')
)
$ArchivePath = $ArchiveCandidates | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1

if (-not $ArchivePath -and ($Action -eq 'install' -or $Action -eq 'check')) {
    Write-Error "Release archive carplay-entrynav-0.1.0-armhf.tar not found in carplay_entrynav\dist or android_app\app\src\main\assets."
    exit 1
}

$SshOpts = @(
    '-p', "$Port",
    '-o', 'HostKeyAlgorithms=+ssh-rsa',
    '-o', 'PubkeyAcceptedKeyTypes=+ssh-rsa',
    '-o', 'StrictHostKeyChecking=no',
    '-o', 'UserKnownHostsFile=/dev/null',
    '-o', 'ConnectTimeout=8'
)
$ScpOpts = @(
    '-P', "$Port",
    '-O',
    '-o', 'HostKeyAlgorithms=+ssh-rsa',
    '-o', 'PubkeyAcceptedKeyTypes=+ssh-rsa',
    '-o', 'StrictHostKeyChecking=no',
    '-o', 'UserKnownHostsFile=/dev/null',
    '-o', 'ConnectTimeout=8'
)

if (-not [string]::IsNullOrEmpty($KeyPath)) {
    if (-not (Test-Path -LiteralPath $KeyPath -PathType Leaf)) {
        Write-Error "SSH key not found: $KeyPath"
        exit 2
    }
    $SshOpts += @('-i', $KeyPath)
    $ScpOpts += @('-i', $KeyPath)
}

$Remote = "$User@$TargetHost"

function Invoke-HuSsh {
    param([string]$Command)
    if ($DryRun) {
        Write-Host "[DryRun] ssh $Remote : $Command"
        return 0
    }
    & ssh.exe @SshOpts $Remote $Command
    return $LASTEXITCODE
}

function Invoke-HuScp {
    param([string]$LocalFile, [string]$RemotePath)
    if ($DryRun) {
        Write-Host "[DryRun] scp $LocalFile -> ${Remote}:$RemotePath"
        return 0
    }
    & scp.exe @ScpOpts $LocalFile "${Remote}:$RemotePath"
    return $LASTEXITCODE
}

switch ($Action) {
    'status' {
        exit (Invoke-HuSsh 'sh /opt/cp/setup.sh status')
    }
    'check-mfi' {
        exit (Invoke-HuSsh '/opt/cp/cp-entrynav --check-mfi')
    }
    'uninstall' {
        $purgeFlag = if ($Purge) { ' --purge' } else { '' }
        exit (Invoke-HuSsh "sh /opt/cp/setup.sh uninstall$purgeFlag")
    }
    'check' {
        $rc = Invoke-HuScp $ArchivePath '/tmp/carplay-entrynav-0.1.0-armhf.tar'
        if ($rc -ne 0) { exit $rc }
        exit (Invoke-HuSsh 'rm -rf /tmp/carplay-entrynav-0.1.0 && tar -xf /tmp/carplay-entrynav-0.1.0-armhf.tar -C /tmp && cd /tmp/carplay-entrynav-0.1.0 && sh setup.sh check')
    }
    'install' {
        Write-Host "Uploading $ArchivePath to ${Remote}:/tmp/..."
        $rc = Invoke-HuScp $ArchivePath '/tmp/carplay-entrynav-0.1.0-armhf.tar'
        if ($rc -ne 0) { exit $rc }
        Write-Host "Running setup.sh check && setup.sh install..."
        $cmd = 'rm -rf /tmp/carplay-entrynav-0.1.0 && tar -xf /tmp/carplay-entrynav-0.1.0-armhf.tar -C /tmp && cd /tmp/carplay-entrynav-0.1.0 && sh setup.sh check && sh setup.sh install && sh /opt/cp/setup.sh status && rm -rf /tmp/carplay-entrynav-0.1.0 /tmp/carplay-entrynav-0.1.0-armhf.tar'
        $rc = Invoke-HuSsh $cmd
        if ($rc -eq 0) {
            Write-Host "Done! Restart HMI with: ssh ... 'killall -9 hmi' or reboot the head unit."
        }
        exit $rc
    }
}
