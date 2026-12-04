# SPDX-License-Identifier: Apache-2.0
<#
    Custom-action entry point for the LibreSpatial installer package (work package WP5).

    Installed next to Install.ps1 as <Program Files>\LibreSpatial\installer\RunAction.ps1 and
    called from the package's deferred custom actions, always as SYSTEM (impersonate="no").
    It exists for two reasons: the MSI custom action command line must stay inside the
    Windows Installer column limit, and the parameter shape of Install.ps1 (which the
    installer team owns) then stays in one place instead of in every custom action row.

    Every endpoint change is still done by Install.ps1: this wrapper adds no logic of its
    own beyond deriving the paths and passing the consent the MSI has already gated on.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidateSet('Apply', 'Repoint', 'Verify', 'Restore', 'Unregister', 'Purge')][string]$Action,
    [string]$EndpointGuid = '',
    [string]$DllFile = '',
    [switch]$Apply,
    [switch]$NoRestart
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$installDir = Split-Path -Parent $PSScriptRoot
$installScript = Join-Path $PSScriptRoot 'Install.ps1'
$programDataRoot = Join-Path $env:ProgramData 'LibreSpatial'
$backupRoot = Join-Path $programDataRoot 'backup'

# Removes %ProgramData%\LibreSpatial (D7). Reparse points are deleted as entries and never
# followed, so a junction planted in the tree cannot take the deletion outside the folder.
function Remove-Tree([string]$Path) {
    $attrs = [System.IO.File]::GetAttributes($Path)
    if (($attrs -band [System.IO.FileAttributes]::ReparsePoint) -ne 0) {
        if (($attrs -band [System.IO.FileAttributes]::Directory) -ne 0) {
            [System.IO.Directory]::Delete($Path, $false)
        } else {
            [System.IO.File]::Delete($Path)
        }
        return
    }
    if (($attrs -band [System.IO.FileAttributes]::Directory) -ne 0) {
        foreach ($child in [System.IO.Directory]::GetFileSystemEntries($Path)) { Remove-Tree $child }
        [System.IO.Directory]::Delete($Path, $false)
    } else {
        [System.IO.File]::Delete($Path)
    }
}

if ($Action -ne 'Purge' -and -not (Test-Path -LiteralPath $installScript)) {
    Write-Error "Install.ps1 is missing from $PSScriptRoot"
    exit 1
}

switch ($Action) {
    'Apply' {
        if (-not $DllFile) { Write-Error 'Apply needs -DllFile'; exit 1 }
        # Install.ps1 records ConsentUnsigned only with -AllowUnsigned, and the MSI reaches
        # this action only when ACCEPT_UNSIGNED=1, so the consent is exported here.
        $env:ACCEPT_UNSIGNED = '1'
        & $installScript -Action Apply -Apply -EndpointGuid $EndpointGuid -DllPath (Join-Path $installDir $DllFile) -BackupDir $backupRoot -AllowUnsigned
    }
    'Verify' {
        if (-not $DllFile) { Write-Error 'Verify needs -DllFile'; exit 1 }
        & $installScript -Action Verify -EndpointGuid $EndpointGuid -DllPath (Join-Path $installDir $DllFile)
    }
    'Repoint' {
        # Upgrade path (WP5b): the MSI installs the new versioned DLL, then this points the
        # existing endpoint record and the registration at it. Same consent gate as Apply.
        if (-not $DllFile) { Write-Error 'Repoint needs -DllFile'; exit 1 }
        $env:ACCEPT_UNSIGNED = '1'
        $repointArgs = @{
            Action       = 'Repoint'
            EndpointGuid = $EndpointGuid
            DllPath      = (Join-Path $installDir $DllFile)
        }
        if ($Apply) { $repointArgs['Apply'] = $true }
        if ($NoRestart) { $repointArgs['NoRestart'] = $true }
        & $installScript @repointArgs
    }
    'Restore' {
        & $installScript -Action Restore
    }
    'Unregister' {
        & $installScript -Action Unregister -Apply
    }
    'Purge' {
        try {
            if ([System.IO.Directory]::Exists($programDataRoot)) { Remove-Tree $programDataRoot }
        } catch {
            # A locked file leaves the folder behind; the uninstall still succeeds (D7 as
            # far as Windows allows it).
        }
        exit 0
    }
}
exit $LASTEXITCODE
