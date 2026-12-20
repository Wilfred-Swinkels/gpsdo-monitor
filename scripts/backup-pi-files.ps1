# backup-pi-files.ps1 -- weekly file backup of the GPSDO Pi to the NAS.
#
# Runs on the Windows PC (the Pi itself has no NAS login, and this way no
# password is stored anywhere): it copies scripts/pi-file-backup.sh to the Pi,
# lets it build a .tar.gz in /tmp (RAM, no SD-card writes), pulls that archive
# over scp, checks the SHA-256, stores it on the NAS and prunes old copies.
#
#   .\scripts\backup-pi-files.ps1                 # defaults below
#   .\scripts\backup-pi-files.ps1 -Keep 20
#
# Needs: an `ssh gpsdo` entry that works without a password prompt (key
# login, already the case) and write access to the NAS folder.
#
# Weekly schedule (one-time, run in PowerShell as the normal user):
#   $a = New-ScheduledTaskAction -Execute 'powershell.exe' -Argument '-NoProfile -ExecutionPolicy Bypass -File "<path-to-repo>\scripts\backup-pi-files.ps1"'
#   $t = New-ScheduledTaskTrigger -Weekly -DaysOfWeek Sunday -At 10:00
#   $s = New-ScheduledTaskSettingsSet -StartWhenAvailable -WakeToRun:$false
#   Register-ScheduledTask -TaskName 'GPSDO Pi file backup' -Action $a -Trigger $t -Settings $s
# StartWhenAvailable runs a missed backup as soon as the PC is on again.

param(
    [string]$PiHost = 'gpsdo',
    [string]$Dest   = '\\192.168.0.157\NASShare\settings hamradio raspi\GPSDO-Pi\files',
    [int]$Keep      = 12
)

$ErrorActionPreference = 'Stop'

$scriptSrc = Join-Path $PSScriptRoot 'pi-file-backup.sh'
$stamp     = Get-Date -Format 'yyyyMMdd-HHmm'
$name      = "gpsdo-pi-files_$stamp.tar.gz"
$remoteSh  = '/tmp/gpsdo-pi-file-backup.sh'
$remoteOut = "/tmp/$name"
$local     = Join-Path $env:TEMP $name
$localSh   = Join-Path $env:TEMP 'gpsdo-pi-file-backup.sh'

function Invoke-Native([string]$What, [scriptblock]$Cmd) {
    & $Cmd
    if ($LASTEXITCODE -ne 0) { throw "$What failed (exit code $LASTEXITCODE)" }
}

try {
    # The .sh must have Unix line endings, whatever Git did on checkout.
    $text = [IO.File]::ReadAllText($scriptSrc) -replace "`r`n", "`n"
    [IO.File]::WriteAllText($localSh, $text, (New-Object Text.UTF8Encoding $false))

    Invoke-Native 'copy script to Pi' { scp -q -o BatchMode=yes $localSh "${PiHost}:$remoteSh" }
    Invoke-Native 'build archive on Pi' { ssh -o BatchMode=yes $PiHost "bash $remoteSh $remoteOut" }

    $remoteHash = (ssh -o BatchMode=yes $PiHost "sha256sum $remoteOut").Split(' ')[0]
    Invoke-Native 'download archive' { scp -q -o BatchMode=yes "${PiHost}:$remoteOut" $local }
    ssh -o BatchMode=yes $PiHost "rm -f $remoteOut $remoteSh"

    $localHash = (Get-FileHash $local -Algorithm SHA256).Hash.ToLower()
    if ($localHash -ne $remoteHash) { throw "checksum mismatch after download (Pi $remoteHash, PC $localHash)" }

    if (-not (Test-Path -LiteralPath $Dest)) { New-Item -ItemType Directory -Force -Path $Dest | Out-Null }
    Copy-Item -LiteralPath $local -Destination $Dest -Force
    $destFile = Join-Path $Dest $name
    $destHash = (Get-FileHash -LiteralPath $destFile -Algorithm SHA256).Hash.ToLower()
    if ($destHash -ne $remoteHash) { throw "checksum mismatch on the NAS copy ($destHash)" }

    # Keep only the newest $Keep archives.
    Get-ChildItem -LiteralPath $Dest -Filter 'gpsdo-pi-files_*.tar.gz' |
        Sort-Object Name -Descending | Select-Object -Skip $Keep |
        ForEach-Object { Remove-Item -LiteralPath $_.FullName -Force; "pruned $($_.Name)" }

    "OK  $destFile  ($([math]::Round((Get-Item -LiteralPath $destFile).Length/1KB,1)) KB, sha256 $remoteHash)"
}
finally {
    Remove-Item -LiteralPath $local, $localSh -Force -ErrorAction SilentlyContinue
}
