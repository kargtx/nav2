<#
.SYNOPSIS
    Windows SSH/SCP installer for the sxDrive (SXDriveG) BMW EntryEvo HMI plugin.
.DESCRIPTION
    Deploys, checks, configures gateway, queries status, or uninstalls the sxDrive
    plugin on an EntryEvo head unit over SSH (port 22, gated by /run/backdoor).
    Supports -DryRun (zero side effects) and -MockRoot (simulated rootfs testing).
#>
param(
    [string]$TargetHost = '192.168.11.11',
    [string]$User = 'root',
    [int]$Port = 22,
    [ValidateSet('check', 'install', 'uninstall', 'status', 'gateway')]
    [string]$Action = 'check',
    [string]$KeyPath = '',
    [switch]$DryRun,
    [string]$MockRoot = '',
    [string]$GatewayIp = '',
    [switch]$Purge,
    [switch]$Force,
    [ValidateSet('G', 'F')]
    [string]$Series = 'G'
)

$ErrorActionPreference = 'Stop'

function Write-Err {
    param([string]$Message)
    Write-Error -Message $Message -ErrorAction Continue
}

if ([string]::IsNullOrWhiteSpace($TargetHost)) {
    Write-Err 'TargetHost must not be empty.'
    exit 2
}
if ($Port -lt 1 -or $Port -gt 65535) {
    Write-Err "Port must be between 1 and 65535 (got $Port)."
    exit 2
}
if (-not [string]::IsNullOrEmpty($KeyPath) -and -not $DryRun -and -not $MockRoot) {
    if (-not (Test-Path -LiteralPath $KeyPath -PathType Leaf)) {
        Write-Err "SSH private key not found: $KeyPath"
        exit 2
    }
}

$RepoRoot = Split-Path -Parent $PSScriptRoot
$PayloadDir = Join-Path $RepoRoot 'sxdrive'

function Test-EntryEvoGatewayIp {
    param([string]$Ip)
    if ([string]::IsNullOrWhiteSpace($Ip)) {
        return $false
    }
    $trimmed = $Ip.Trim()
    $parsed = $null
    if (-not [System.Net.IPAddress]::TryParse($trimmed, [ref]$parsed)) {
        return $false
    }
    if ($parsed.AddressFamily -ne [System.Net.Sockets.AddressFamily]::InterNetwork) {
        return $false
    }
    $b = $parsed.GetAddressBytes()
    # Link-local 169.254.1.0 .. 169.254.254.255 (reject 169.254.0.x and 169.254.255.x)
    if ($b[0] -eq 169 -and $b[1] -eq 254) {
        return ($b[2] -ge 1 -and $b[2] -le 254)
    }
    # RFC1918 private subnets
    if ($b[0] -eq 10) { return $true }
    if ($b[0] -eq 172 -and $b[1] -ge 16 -and $b[1] -le 31) { return $true }
    if ($b[0] -eq 192 -and $b[1] -eq 168) { return $true }
    return $false
}

function Resolve-PayloadPaths {
    param([string]$RootPayloadDir)
    $stageRoot = $RootPayloadDir
    $stageFolderName = if ($Series -eq 'F') { 'dist\sxdrive-stage-f' } else { 'dist\sxdrive-stage' }
    $distStage = Join-Path $RootPayloadDir $stageFolderName
    $directPlug = Join-Path $RootPayloadDir 'opt\hmi\data\ro\Plugins\SXDriveG'
    $distPlug = Join-Path $distStage 'opt\hmi\data\ro\Plugins\SXDriveG'

    if (Test-Path -LiteralPath $directPlug -PathType Container) {
        $stageRoot = $RootPayloadDir
        $plugDir = $directPlug
    } elseif (Test-Path -LiteralPath $distPlug -PathType Container) {
        $stageRoot = $distStage
        $plugDir = $distPlug
    } else {
        $stageRoot = $RootPayloadDir
        $plugDir = $RootPayloadDir
    }

    $rulesFile = Join-Path $stageRoot 'etc\firewall\entrynav-sxdrive.rules'
    if (-not (Test-Path -LiteralPath $rulesFile -PathType Leaf)) {
        $rulesFile = Join-Path $RootPayloadDir 'entrynav-sxdrive.rules'
    }

    return @{
        StageRoot = $stageRoot
        PluginSrc = $plugDir
        RulesSrc  = $rulesFile
    }
}

# ---- Mode 1: -DryRun (zero network calls, zero filesystem changes) ----------------------------------------
if ($DryRun) {
    Write-Output "DRYRUN: Target=${User}@${TargetHost}:${Port} Action=${Action}"
    if (-not [string]::IsNullOrEmpty($KeyPath)) {
        Write-Output "DRYRUN: KeyPath=${KeyPath}"
    }
    if (-not [string]::IsNullOrEmpty($MockRoot)) {
        Write-Output "DRYRUN: MockRoot=${MockRoot} (untouched)"
    }
    if (-not [string]::IsNullOrEmpty($GatewayIp)) {
        Write-Output "DRYRUN: GatewayIp=${GatewayIp}"
    }
    if ($Purge) {
        Write-Output "DRYRUN: Purge=True"
    }
    Write-Output "DRYRUN: Preflight check TCP ${TargetHost}:${Port} and /run/backdoor (sshd.rules)"
    Write-Output "DRYRUN: Stage archive in /tmp/sxdrive-stage (note: /var/local is noexec, never used for staging)"
    if ($Action -eq 'check' -or $Action -eq 'install') {
        if ($Action -eq 'install') {
            Write-Output "DRYRUN: Remount / rw -> atomic /opt/.entrynav-sxdrive.new swap -> remount / ro"
        }
        Write-Output "DRYRUN: Execute /bin/sh /tmp/sxdrive-stage/setup.sh ${Action}"
    } elseif ($Action -eq 'uninstall') {
        $purgeArg = if ($Purge) { ' --purge' } else { '' }
        Write-Output "DRYRUN: Remount / rw -> remove owned SXDriveG & rules -> remount / ro"
        Write-Output "DRYRUN: Execute /bin/sh /opt/hmi/data/ro/Plugins/SXDriveG/setup.sh uninstall${purgeArg}"
    } elseif ($Action -eq 'gateway') {
        $gwArg = if (-not [string]::IsNullOrEmpty($GatewayIp)) { " $GatewayIp" } else { '' }
        Write-Output "DRYRUN: Execute /bin/sh /opt/hmi/data/ro/Plugins/SXDriveG/setup.sh gateway${gwArg}"
    } else {
        Write-Output "DRYRUN: Execute /bin/sh /opt/hmi/data/ro/Plugins/SXDriveG/setup.sh status"
    }
    exit 0
}

# ---- Mode 2: -MockRoot (simulated EntryEvo rootfs execution) ---------------------------------------------
if (-not [string]::IsNullOrEmpty($MockRoot)) {
    if (-not (Test-Path -LiteralPath $MockRoot -PathType Container)) {
        Write-Err "MockRoot directory does not exist: $MockRoot"
        exit 2
    }

    $backdoorPath = Join-Path $MockRoot 'run\backdoor'
    if (-not (Test-Path -LiteralPath $backdoorPath)) {
        Write-Err "Preflight failed: /run/backdoor is absent in MockRoot (SSH port 22 gated by sshd.rules)"
        exit 4
    }

    $pluginsDir   = Join-Path $MockRoot 'opt\hmi\data\ro\Plugins'
    $targetPlugin = Join-Path $pluginsDir 'SXDriveG'
    $rulesPath    = Join-Path $MockRoot 'etc\firewall\entrynav-sxdrive.rules'
    $dataDir      = Join-Path $MockRoot 'var\local\data\EntryNavApps'
    $stageDir     = Join-Path $MockRoot 'tmp\sxdrive-stage'
    $mountsPath   = Join-Path $MockRoot 'proc\mounts'
    $hmiLibDir    = Join-Path $MockRoot 'opt\hmi\lib'

    function Test-MockRootReadOnly {
        if (Test-Path -LiteralPath $mountsPath -PathType Leaf) {
            $rootLine = Get-Content -LiteralPath $mountsPath | Where-Object {
                $cols = ($_.Trim() -split '\s+')
                ($cols.Count -ge 4) -and ($cols[1] -eq '/')
            } | Select-Object -Last 1
            if ($rootLine) {
                $cols = ($rootLine.Trim() -split '\s+')
                $opts = $cols[3] -split ','
                if ($opts -notcontains 'ro') {
                    return $false
                }
            }
        }
        return $true
    }

    function Test-MockPluginOursOrMissing {
        if (-not (Test-Path -LiteralPath $targetPlugin)) {
            return $true
        }
        return (Test-Path -LiteralPath (Join-Path $targetPlugin '.installed-by-entrynav-apps') -PathType Leaf)
    }

    function Test-MockRulesOursOrMissing {
        if (-not (Test-Path -LiteralPath $rulesPath)) {
            return $true
        }
        if (-not (Test-Path -LiteralPath $rulesPath -PathType Leaf)) {
            return $false
        }
        $firstLine = Get-Content -LiteralPath $rulesPath -TotalCount 1
        return ($null -ne $firstLine -and $firstLine.StartsWith('# EntryNav-Apps'))
    }

    function Test-MockFrameworksPresent {
        $appFw  = Join-Path $hmiLibDir 'libAppFramework.A.so'
        $coreFw = Join-Path $hmiLibDir 'libCoreFramework.A.so'
        return ((Test-Path -LiteralPath $appFw -PathType Leaf) -and (Test-Path -LiteralPath $coreFw -PathType Leaf))
    }

    function Test-MockPayloadChecksums {
        param([string]$StageRootPath)
        $md5File = Join-Path $StageRootPath 'MD5SUMS'
        if (-not (Test-Path -LiteralPath $md5File -PathType Leaf)) {
            return $true
        }
        foreach ($line in (Get-Content -LiteralPath $md5File)) {
            if ([string]::IsNullOrWhiteSpace($line)) { continue }
            if ($line -match '^([0-9a-f]{32})\s\s(.+)$') {
                $expected = $matches[1].ToLowerInvariant()
                $relPath  = $matches[2].Replace('/', '\')
                $fullPath = Join-Path $StageRootPath $relPath
                if (-not (Test-Path -LiteralPath $fullPath -PathType Leaf)) {
                    Write-Err "MD5SUMS missing file: $relPath"
                    return $false
                }
                $actual = (Get-FileHash -LiteralPath $fullPath -Algorithm MD5).Hash.ToLowerInvariant()
                if ($actual -ne $expected) {
                    Write-Err "MD5SUMS mismatch for ${relPath}: expected $expected, got $actual"
                    return $false
                }
            }
        }
        return $true
    }

    switch ($Action) {
        'check' {
            if (-not (Test-Path -LiteralPath $PayloadDir -PathType Container)) {
                Write-Err "Payload directory missing: $PayloadDir"
                exit 2
            }
            if (-not (Test-MockRootReadOnly)) {
                Write-Err "STOP: rootfs / is not read-only (rw) in $mountsPath"
                exit 5
            }
            if (-not (Test-MockPluginOursOrMissing)) {
                Write-Err "STOP: foreign SXDriveG exists without .installed-by-entrynav-apps"
                exit 6
            }
            if (-not (Test-MockRulesOursOrMissing)) {
                Write-Err "STOP: foreign entrynav-sxdrive.rules exists without EntryNav-Apps header"
                exit 6
            }
            if (-not (Test-MockFrameworksPresent)) {
                Write-Err "STOP: missing libAppFramework.A.so or libCoreFramework.A.so in $hmiLibDir"
                exit 8
            }
            $paths = Resolve-PayloadPaths -RootPayloadDir $PayloadDir
            if (-not (Test-MockPayloadChecksums -StageRootPath $paths.StageRoot)) {
                exit 9
            }
            Write-Output 'MOCK CHECK OK'
            exit 0
        }
        'install' {
            if (-not (Test-Path -LiteralPath $PayloadDir -PathType Container)) {
                Write-Err "Payload directory missing: $PayloadDir"
                exit 2
            }
            if (-not (Test-MockRootReadOnly)) {
                Write-Err "STOP: rootfs / is already rw; reboot before install"
                exit 5
            }
            if (-not (Test-MockPluginOursOrMissing)) {
                if ($Force) {
                    Remove-Item -Recurse -Force -LiteralPath $targetPlugin
                } else {
                    Write-Err "STOP: foreign SXDriveG directory lacks .installed-by-entrynav-apps"
                    exit 6
                }
            }
            if (-not (Test-MockRulesOursOrMissing)) {
                Write-Err "STOP: foreign entrynav-sxdrive.rules lacks EntryNav-Apps header"
                exit 6
            }
            if (-not (Test-MockFrameworksPresent)) {
                Write-Err "STOP: missing framework libraries in $hmiLibDir"
                exit 8
            }
            $paths = Resolve-PayloadPaths -RootPayloadDir $PayloadDir
            if (-not (Test-MockPayloadChecksums -StageRootPath $paths.StageRoot)) {
                exit 9
            }
            if (-not (Test-Path -LiteralPath $paths.RulesSrc -PathType Leaf)) {
                Write-Err "Missing firewall rules source: $($paths.RulesSrc)"
                exit 9
            }
            $ruleHeader = Get-Content -LiteralPath $paths.RulesSrc -TotalCount 1
            if (-not ($ruleHeader -and $ruleHeader.StartsWith('# EntryNav-Apps'))) {
                Write-Err "Firewall rules source lacks '# EntryNav-Apps' line-1 marker"
                exit 9
            }

            if (Test-Path -LiteralPath $stageDir) {
                Remove-Item -Recurse -Force -LiteralPath $stageDir
            }
            New-Item -ItemType Directory -Force -Path $stageDir | Out-Null
            Copy-Item -Recurse -Force -Path (Join-Path $paths.StageRoot '*') -Destination $stageDir

            New-Item -ItemType Directory -Force -Path $targetPlugin | Out-Null
            $pluginCopyFiles = @(
                'SXDriveG.manifest',
                'SXDriveG.xml',
                'SXDriveG_ALL_Images.zip',
                'SXDriveG_ALL_Texts.zip',
                'VERSION',
                'plugin.json',
                'setup.sh',
                'frameworks.md5',
                'sxdrive-profile.conf.example',
                'libSXDriveG.so',
                'sxdrive-worker',
                'ena-gateway'
            )
            foreach ($fname in $pluginCopyFiles) {
                $srcCandidate = Join-Path $paths.PluginSrc $fname
                if (-not (Test-Path -LiteralPath $srcCandidate -PathType Leaf)) {
                    $srcCandidate = Join-Path $PayloadDir $fname
                }
                if (Test-Path -LiteralPath $srcCandidate -PathType Leaf) {
                    Copy-Item -Force -Path $srcCandidate -Destination (Join-Path $targetPlugin $fname)
                }
            }
            $stageMd5 = Join-Path $paths.StageRoot 'MD5SUMS'
            if (Test-Path -LiteralPath $stageMd5 -PathType Leaf) {
                Copy-Item -Force -Path $stageMd5 -Destination (Join-Path $targetPlugin 'MD5SUMS')
            }
            New-Item -ItemType File -Force -Path (Join-Path $targetPlugin '.installed-by-entrynav-apps') | Out-Null

            New-Item -ItemType Directory -Force -Path (Split-Path -Parent $rulesPath) | Out-Null
            Copy-Item -Force -Path $paths.RulesSrc -Destination $rulesPath

            New-Item -ItemType Directory -Force -Path $dataDir | Out-Null
            $profileExample = Join-Path $targetPlugin 'sxdrive-profile.conf.example'
            $profileTarget  = Join-Path $dataDir 'sxdrive-profile.conf'
            if ((Test-Path -LiteralPath $profileExample -PathType Leaf) -and -not (Test-Path -LiteralPath $profileTarget)) {
                Copy-Item -Force -Path $profileExample -Destination $profileTarget
            }

            Write-Output 'MOCK INSTALL OK (ro restored)'
            exit 0
        }
        'status' {
            $inst = Test-Path -LiteralPath (Join-Path $targetPlugin '.installed-by-entrynav-apps') -PathType Leaf
            $rul  = (Test-MockRulesOursOrMissing) -and (Test-Path -LiteralPath $rulesPath -PathType Leaf)
            $gwFile = Join-Path $dataDir 'gateway-ip.txt'
            $gwVal  = 'none'
            if (Test-Path -LiteralPath $gwFile -PathType Leaf) {
                $rawGw = (Get-Content -LiteralPath $gwFile -TotalCount 1)
                if (-not [string]::IsNullOrWhiteSpace($rawGw)) { $gwVal = $rawGw.Trim() }
            }
            $profFile = Join-Path $dataDir 'sxdrive-profile.conf'
            $profCfg  = $false
            if (Test-Path -LiteralPath $profFile -PathType Leaf) {
                $profLines = Get-Content -LiteralPath $profFile
                if ($profLines -match '^\s*PROFILE_ENABLED\s*=\s*1\s*$') {
                    $profCfg = $true
                }
            }
            Write-Output "STATUS: installed=$inst rules=$rul gateway=$gwVal profile_configured=$profCfg"
            exit 0
        }
        'gateway' {
            if (-not (Test-EntryEvoGatewayIp -Ip $GatewayIp)) {
                Write-Err "Invalid gateway IP (must be 169.254.1..254.x or RFC1918 private IPv4): '$GatewayIp'"
                exit 7
            }
            New-Item -ItemType Directory -Force -Path $dataDir | Out-Null
            $gwTarget = Join-Path $dataDir 'gateway-ip.txt'
            [System.IO.File]::WriteAllText($gwTarget, $GatewayIp.Trim() + "`n", (New-Object System.Text.UTF8Encoding($false)))
            Write-Output "MOCK GATEWAY SAVED: $($GatewayIp.Trim())"
            exit 0
        }
        'uninstall' {
            if (-not (Test-MockRootReadOnly)) {
                Write-Err "STOP: rootfs / is already rw; reboot before uninstall"
                exit 5
            }
            if (-not (Test-MockPluginOursOrMissing)) {
                Write-Err "STOP: foreign SXDriveG directory lacks .installed-by-entrynav-apps; refusing removal"
                exit 6
            }
            if (-not (Test-MockRulesOursOrMissing)) {
                Write-Err "STOP: foreign entrynav-sxdrive.rules lacks EntryNav-Apps header; refusing removal"
                exit 6
            }
            if (Test-Path -LiteralPath (Join-Path $targetPlugin '.installed-by-entrynav-apps')) {
                Remove-Item -Recurse -Force -LiteralPath $targetPlugin
            }
            if (Test-Path -LiteralPath $rulesPath) {
                Remove-Item -Force -LiteralPath $rulesPath
            }
            if ($Purge) {
                $profFile = Join-Path $dataDir 'sxdrive-profile.conf'
                if (Test-Path -LiteralPath $profFile) {
                    Remove-Item -Force -LiteralPath $profFile
                }
                $hasSibling = $false
                if (Test-Path -LiteralPath $pluginsDir -PathType Container) {
                    foreach ($dir in (Get-ChildItem -LiteralPath $pluginsDir -Directory)) {
                        if ($dir.Name -ne 'SXDriveG' -and (Test-Path -LiteralPath (Join-Path $dir.FullName '.installed-by-entrynav-apps'))) {
                            $hasSibling = $true
                            break
                        }
                    }
                }
                if (-not $hasSibling -and (Test-Path -LiteralPath $dataDir)) {
                    Remove-Item -Recurse -Force -LiteralPath $dataDir
                }
            }
            Write-Output 'MOCK UNINSTALL OK'
            exit 0
        }
    }
}

# ---- Mode 3: Live SSH/SCP Execution -----------------------------------------------------------------------
$sshCmd = Get-Command 'ssh.exe' -ErrorAction SilentlyContinue
$scpCmd = Get-Command 'scp.exe' -ErrorAction SilentlyContinue
if (-not $sshCmd -or -not $scpCmd) {
    Write-Err 'OpenSSH client tools (ssh.exe and scp.exe) are required for live deployment.'
    exit 2
}

if ($Action -eq 'gateway' -and -not [string]::IsNullOrEmpty($GatewayIp)) {
    if (-not (Test-EntryEvoGatewayIp -Ip $GatewayIp)) {
        Write-Err "Invalid gateway IP (must be 169.254.1..254.x or RFC1918 private IPv4): '$GatewayIp'"
        exit 7
    }
}

$tcp = New-Object System.Net.Sockets.TcpClient
try {
    $async = $tcp.BeginConnect($TargetHost, $Port, $null, $null)
    if (-not $async.AsyncWaitHandle.WaitOne(1500, $false)) {
        Write-Err "TCP preflight timed out connecting to ${TargetHost}:${Port}. Verify ENET link and /run/backdoor."
        exit 2
    }
    $tcp.EndConnect($async)
} catch {
    Write-Err "TCP preflight failed for ${TargetHost}:${Port} (port closed or /run/backdoor inactive): $($_.Exception.Message)"
    exit 2
} finally {
    $tcp.Dispose()
}

$sshOpts = @('-p', "$Port", '-o', 'ConnectTimeout=5')
$scpOpts = @('-P', "$Port", '-o', 'ConnectTimeout=5')
if (-not [string]::IsNullOrEmpty($KeyPath)) {
    $sshOpts += @('-i', $KeyPath, '-o', 'BatchMode=yes')
    $scpOpts += @('-i', $KeyPath, '-o', 'BatchMode=yes')
}
$remote = "${User}@${TargetHost}"

& $sshCmd.Source @sshOpts $remote 'test -e /run/backdoor'
if ($LASTEXITCODE -ne 0) {
    Write-Err "Remote preflight failed: /run/backdoor not present on $remote (sshd.rules gate inactive)."
    exit 4
}

if ($Action -eq 'check' -or $Action -eq 'install') {
    if (-not (Test-Path -LiteralPath $PayloadDir -PathType Container)) {
        Write-Err "Payload directory missing: $PayloadDir"
        exit 2
    }
    $tarCmd = Get-Command 'tar.exe' -ErrorAction SilentlyContinue
    if (-not $tarCmd) {
        Write-Err 'tar.exe is required to package sxdrive for live upload.'
        exit 2
    }
    $paths = Resolve-PayloadPaths -RootPayloadDir $PayloadDir
    $tmpTar = Join-Path ([System.IO.Path]::GetTempPath()) ("sxdrive-stage-" + [System.Guid]::NewGuid().ToString('N') + ".tar.gz")
    try {
        & $tarCmd.Source -czf $tmpTar -C $paths.StageRoot .
        if ($LASTEXITCODE -ne 0) {
            Write-Err 'Failed to create release tarball with tar.exe.'
            exit 9
        }
        & $scpCmd.Source @scpOpts $tmpTar "${remote}:/tmp/sxdrive-release.tar.gz"
        if ($LASTEXITCODE -ne 0) {
            Write-Err 'Failed to upload /tmp/sxdrive-release.tar.gz via scp.exe.'
            exit 9
        }
        $preClean = ''
        if ($Action -eq 'install' -and $Force) {
            $preClean = 'if [ -e /opt/hmi/data/ro/Plugins/SXDriveG ] && [ ! -e /opt/hmi/data/ro/Plugins/SXDriveG/.installed-by-entrynav-apps ]; then mount -o remount,rw / && rm -rf /opt/hmi/data/ro/Plugins/SXDriveG && mount -o remount,ro /; fi && '
        }
        $postProfile = ''
        if ($Action -eq 'install' -and $Series -eq 'F') {
            $postProfile = " && mkdir -p /var/local/data/EntryNavApps && printf 'PROFILE_ENABLED=1\nECU_TARGET_ADDR=29\nECU_SOURCE_ADDR=F4\nHSFZ_PORT=6801\nUDS_SESSION_REQ=\nUDS_STATUS_REQ=22 DB E1\nUDS_DISABLE_REQ=2E DB E1 00\nUDS_RESTORE_REQ=2E DB E1 01\nUDS_POSITIVE_PREFIX=\n' > /var/local/data/EntryNavApps/sxdrive-profile.conf && chmod 0644 /var/local/data/EntryNavApps/sxdrive-profile.conf"
        }
        $remoteCmd = "${preClean}rm -rf /tmp/sxdrive-stage && mkdir -p /tmp/sxdrive-stage && tar -xzf /tmp/sxdrive-release.tar.gz -C /tmp/sxdrive-stage && /bin/sh /tmp/sxdrive-stage/setup.sh $Action${postProfile}"
        & $sshCmd.Source @sshOpts $remote $remoteCmd
        exit $LASTEXITCODE
    } finally {
        if (Test-Path -LiteralPath $tmpTar) {
            Remove-Item -Force -LiteralPath $tmpTar -ErrorAction SilentlyContinue
        }
    }
} else {
    $setupPath = '/opt/hmi/data/ro/Plugins/SXDriveG/setup.sh'
    $cmdArgs = $Action
    if ($Action -eq 'gateway' -and -not [string]::IsNullOrEmpty($GatewayIp)) {
        $cmdArgs = "gateway $GatewayIp"
    } elseif ($Action -eq 'uninstall' -and $Purge) {
        $cmdArgs = 'uninstall --purge'
    }
    & $sshCmd.Source @sshOpts $remote "/bin/sh $setupPath $cmdArgs"
    exit $LASTEXITCODE
}
