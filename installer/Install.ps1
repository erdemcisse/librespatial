# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 the LibreSpatial contributors

#Requires -Version 5.1
<#
.SYNOPSIS
    LibreSpatial audio processing object: probe, apply, verify, restore, unregister, repoint.

.DESCRIPTION
    Every action is a dry run unless -Apply is given. Apply changes exactly one
    endpoint - the default render device at install time, or the endpoint pinned
    with -EndpointGuid or TARGET_ENDPOINT - writes into the highest-priority
    effect slot that already holds an effect (EFX, MFX, SFX, LFX), backs the
    endpoint up first and rolls every write back if a later step fails.

    Repoint is the upgrade path: it registers the effect class from the new
    version's DLL in the install directory and points the install record at it,
    without touching the slot. A fresh install has no record and uses Apply.

    Exit codes: 0 success, 1 failure, 1602 unsigned install declined,
    1223 elevation refused.
#>
[CmdletBinding()]
param(
    [ValidateSet('Probe', 'Apply', 'Verify', 'Restore', 'Unregister', 'Repoint')]
    [string]$Action = 'Probe',
    [string]$EndpointName = '',
    [string]$EndpointGuid = '',
    [string]$Slot = '',
    [string]$Clsid = '{7F3C1A52-9B21-4A11-8E5E-2C44911D6AE0}',
    [string]$BackupDir = '',
    [string]$DllPath = '',
    [switch]$AllowUnsigned,
    [switch]$NoRestart,
    [switch]$Apply
)

$ErrorActionPreference = 'Stop'

# registry layout of the audio effects
$FxGuid = '{d04e05a6-594b-4fb6-a80d-01af5eed7d1d}'
$ModeGuid = '{d3993a3f-99c2-4402-b5ec-a92a0367664b}'
$SlotIndex = @{ LFX = 1; GFX = 2; SFX = 5; MFX = 6; EFX = 7 }
$SlotOrder = @('EFX', 'MFX', 'SFX', 'LFX')

# install record
$ProductKeyName = 'HKLM\SOFTWARE\LibreSpatial'
$ProductKey = 'HKLM:\SOFTWARE\LibreSpatial'
$ProductSubKey = 'SOFTWARE\LibreSpatial'
$GuardKey = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Audio'
$GuardValue = 'DisableProtectedAudioDG'
$GuardAbsent = '<absent>'
$ConsentValue = 'ConsentUnsigned'
$RecordPrefix = 'OriginalAPO'
$DllNameValue = 'ApoDllName'
$DllPathValue = 'ApoDllPath'
$EndpointValue = 'EndpointGuid'
$DllBaseName = 'LibreSpatialApo'
$ModeSetValue = '{C18E2F7E-933D-4965-B7D1-1EEF228D2AF3}'
$UsersSid = 'S-1-5-32-545'
$LocalServiceSid = 'S-1-5-19'
$AdminsSid = 'S-1-5-32-544'
$SystemSid = 'S-1-5-18'
$RenderRoot = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Render'

# files
$programDataBase = $env:ProgramData
if ([string]::IsNullOrWhiteSpace($programDataBase)) { $programDataBase = 'C:\ProgramData' }
$ProgramDataRoot = Join-Path -Path $programDataBase -ChildPath 'LibreSpatial'
$BackupRootDefault = Join-Path -Path $ProgramDataRoot -ChildPath 'backup'
$ConfigDir = Join-Path -Path $ProgramDataRoot -ChildPath 'config'
$ConfigPath = Join-Path -Path $ConfigDir -ChildPath 'config.json'
$LogDir = Join-Path -Path $ProgramDataRoot -ChildPath 'logs'
$ApoDir = Join-Path -Path $ProgramDataRoot -ChildPath 'apo'
$ConfigText = '{"schemaVersion":1,"bypass":false}'

# exit codes
$ExitFailure = 1
$ExitDeclined = 1602
$ExitElevationRefused = 1223

# Windows PowerShell 5.1 started from a PowerShell 7 window inherits PowerShell 7's module
# path; the first Get-Acl then loads the 7.x security module, whose type data collides with
# 5.1's ("member ... is already present"). Keep only the entries 5.1 can use.
function Get-DesktopModulePath {
    param([string]$PathText)
    if ([string]::IsNullOrEmpty($PathText)) { return '' }
    $kept = @($PathText.Split(';') | Where-Object {
            ($_ -ne '') -and ($_ -notmatch '(^|\\)PowerShell\\')
        })
    return ($kept -join ';')
}

function Repair-DesktopModulePath {
    if ($PSVersionTable.PSEdition -ne 'Desktop') { return }
    $env:PSModulePath = Get-DesktopModulePath -PathText $env:PSModulePath
}

function Get-Prop {
    param($InputObject, [string]$Name)
    if ($null -eq $InputObject) { return $null }
    if ($InputObject -is [System.Collections.IDictionary]) {
        if ($InputObject.Contains($Name)) { return $InputObject[$Name] }
        return $null
    }
    $property = $InputObject.PSObject.Properties[$Name]
    if ($null -eq $property) { return $null }
    return $property.Value
}

function New-Precondition {
    param([bool]$Ok, [string]$Reason)
    return (New-Object psobject -Property @{ Ok = $Ok; Reason = $Reason })
}

function New-TargetChoice {
    param($Endpoint, [string]$Source, [string]$Wanted)
    return (New-Object psobject -Property @{ Endpoint = $Endpoint; Source = $Source; Wanted = $Wanted })
}

function New-RepointChoice {
    param([bool]$Ok, [string]$DeviceKey, [string]$Record, [string]$Source, [string]$Reason)
    return (New-Object psobject -Property @{ Ok = $Ok; DeviceKey = $DeviceKey; Record = $Record; Source = $Source; Reason = $Reason })
}

function Get-DeviceKey {
    param([string]$Id)
    $text = [string]$Id
    if ([string]::IsNullOrWhiteSpace($text)) { return '' }
    $text = $text.Trim()
    if ($text -match '\{([0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12})\}\s*$') {
        $text = $matches[1]
    }
    return $text.ToLowerInvariant()
}

function ConvertTo-RegSubPath {
    param([string]$Path)
    $text = [string]$Path
    if ([string]::IsNullOrWhiteSpace($text)) { return '' }
    if ($text -match '^Microsoft\.PowerShell\.Core\\Registry::') { $text = $text.Substring($text.IndexOf('::') + 2) }
    $text = $text.Trim()
    if ($text -match '^HKEY_LOCAL_MACHINE\\(.*)$') { return $matches[1] }
    if ($text -match '^HKLM:\\(.*)$') { return $matches[1] }
    if ($text -match '^HKLM:(.*)$') { return $matches[1].TrimStart('\') }
    if ($text -match '^HKEY_CURRENT_USER\\(.*)$') { return $matches[1] }
    if ($text -match '^HKCU:\\(.*)$') { return $matches[1] }
    if ($text -match '^HKCU:(.*)$') { return $matches[1].TrimStart('\') }
    return $text.TrimStart('\')
}

function ConvertTo-PsPath {
    param([string]$Path)
    $text = [string]$Path
    if ([string]::IsNullOrWhiteSpace($text)) { return '' }
    $text = $text.Trim()
    if ($text -match '^Microsoft\.PowerShell\.Core\\Registry::') { $text = $text.Substring($text.IndexOf('::') + 2) }
    if ($text -eq 'HKLM:') { return 'HKLM:\' }
    if ($text -match '^HKLM:\\') { return $text }
    if ($text -match '^HKLM:') { return ('HKLM:\' + $text.Substring(5)) }
    if ($text -match '^HKEY_LOCAL_MACHINE') { return ('HKLM:' + $text.Substring(18)) }
    if ($text -match '^HKEY_CURRENT_USER') { return ('HKCU:' + $text.Substring(18)) }
    return $text
}

function Test-Admin {
    $identity = [System.Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = New-Object System.Security.Principal.WindowsPrincipal($identity)
    return $principal.IsInRole([System.Security.Principal.WindowsBuiltInRole]::Administrator)
}

function Open-WriteKey {
    param([string]$Path)
    $sub = ConvertTo-RegSubPath -Path $Path
    if ([string]::IsNullOrWhiteSpace($sub)) { throw ('not a registry key: ' + $Path) }
    $root = [Microsoft.Win32.Registry]::LocalMachine
    if (($Path -match '^HKCU:') -or ($Path -match '^HKEY_CURRENT_USER')) { $root = [Microsoft.Win32.Registry]::CurrentUser }
    # FxProperties grants administrators SetValue and ReadKey only, so KEY_WRITE is refused even
    # for an elevated administrator or for SYSTEM (docs/PLATFORM.md:55). The rights-limited open
    # is the call that works there; it behaves the same on the keys this installer owns.
    $writeKey = $root.OpenSubKey($sub, [Microsoft.Win32.RegistryKeyPermissionCheck]::ReadWriteSubTree, [System.Security.AccessControl.RegistryRights]::SetValue)
    if ($null -eq $writeKey) { throw ('cannot open for writing: ' + $Path) }
    return $writeKey
}

function Set-StringValue {
    param([string]$Path, [string]$Name, [string]$Value)
    $key = Open-WriteKey -Path $Path
    try {
        $key.SetValue($Name, [string]$Value, [Microsoft.Win32.RegistryValueKind]::String)
    } finally {
        $key.Close()
    }
}

function Set-DwordValue {
    param([string]$Path, [string]$Name, [uint32]$Value)
    $key = Open-WriteKey -Path $Path
    try {
        $key.SetValue($Name, [uint32]$Value, [Microsoft.Win32.RegistryValueKind]::DWord)
    } finally {
        $key.Close()
    }
}

function Set-MultiString {
    param([string]$Path, [string]$Name, [string[]]$Values)
    $key = Open-WriteKey -Path $Path
    try {
        $key.SetValue($Name, [string[]]$Values, [Microsoft.Win32.RegistryValueKind]::MultiString)
    } finally {
        $key.Close()
    }
}

# PKEY_FX_StreamEffectClsid and its MFX/EFX siblings (,5 ,6 ,7) hold one CLSID as a string; only the
# composite keys (,13 ,14 ,15) are multi-strings that list several effects. The APO runs the
# displaced effect itself as its child (OriginalAPO record), so the slot holds our CLSID alone.
function Get-SlotValueKind {
    param([string]$FxKey, [string]$Name)
    if (-not (Test-Path -LiteralPath $FxKey)) { return 'Absent' }
    $key = Get-Item -LiteralPath $FxKey
    if ($null -eq $key.GetValue($Name)) { return 'Absent' }
    return [string]$key.GetValueKind($Name)
}

function Write-SlotValue {
    param([string]$FxKey, [string]$Name, [string]$Clsid)
    Set-StringValue -Path $FxKey -Name $Name -Value $Clsid
}

# Puts a slot back as it was: its values in the recorded type, or no value at all when it was
# absent. An unknown type keeps the earlier behaviour (multi-string).
function Restore-SlotValue {
    param([string]$FxKey, [string]$Name, [string[]]$Values, [string]$ValueKind)
    $list = @($Values | Where-Object { -not [string]::IsNullOrWhiteSpace($_) })
    if (($ValueKind -eq 'Absent') -or ($list.Count -eq 0)) {
        if ((Get-SlotValueKind -FxKey $FxKey -Name $Name) -eq 'Absent') { return }
        if (-not (Remove-Value -Path $FxKey -Name $Name)) { throw ('cannot remove slot value ' + $Name + ' under ' + $FxKey) }
        return
    }
    if ($ValueKind -eq 'String') {
        Set-StringValue -Path $FxKey -Name $Name -Value ([string]$list[0])
        return
    }
    Set-MultiString -Path $FxKey -Name $Name -Values $list
}

function Remove-Value {
    param([string]$Path, [string]$Name)
    if ([string]::IsNullOrWhiteSpace($Name)) { return $false }
    if (-not (Test-Path -LiteralPath $Path)) { return $false }
    $key = $null
    try {
        $key = Open-WriteKey -Path $Path
        $key.DeleteValue($Name, $false)
        return $true
    } catch {
        return $false
    } finally {
        if ($null -ne $key) { $key.Close() }
    }
}

function Remove-ProductKey {
    param([string]$Path)
    $sub = ConvertTo-RegSubPath -Path $Path
    if ([string]::IsNullOrWhiteSpace($sub)) { return 'missing' }
    $sub = $sub.TrimEnd('\')
    if ($sub -ine $ProductSubKey) { throw ('refusing to delete a key that is not ours: ' + $Path) }
    $psPath = (ConvertTo-PsPath -Path $Path).TrimEnd('\')
    if (-not (Test-Path -LiteralPath $psPath)) { return 'missing' }
    $recordPath = $psPath + '\' + $RecordPrefix
    if (Test-Path -LiteralPath $recordPath) {
        & reg.exe delete ('HKLM\' + $sub + '\' + $RecordPrefix) /f | Out-Null
        if ($LASTEXITCODE -ne 0) { return 'denied' }
    }
    & reg.exe delete ('HKLM\' + $sub) /f | Out-Null
    if ($LASTEXITCODE -ne 0) { return 'denied' }
    return 'deleted'
}

function Get-RegValue {
    param([string]$Path, [string]$Name)
    if (-not (Test-Path -LiteralPath $Path)) { return $null }
    $item = $null
    try { $item = Get-ItemProperty -LiteralPath $Path -ErrorAction Stop } catch { return $null }
    if ($null -eq $item) { return $null }
    $property = $item.PSObject.Properties[$Name]
    if ($null -eq $property) { return $null }
    return $property.Value
}

function Get-BackupAclSpec {
    return 'S-1-5-32-544:FullControl;S-1-5-18:FullControl;inheritance:protected'
}

function Get-ConfigAclSpec {
    return 'S-1-5-32-545:Modify;S-1-5-19:ReadAndExecute;S-1-5-32-544:FullControl;S-1-5-18:FullControl;inheritance:protected'
}

function Get-LogsAclSpec {
    return 'S-1-5-19:Modify;S-1-5-32-544:FullControl;S-1-5-18:FullControl;inheritance:protected'
}

function Assert-NoReparsePoint {
    param([string]$Path)
    if ([string]::IsNullOrWhiteSpace($Path)) { return }
    $current = [System.IO.Path]::GetFullPath($Path)
    while (-not [string]::IsNullOrWhiteSpace($current)) {
        if ([System.IO.Directory]::Exists($current) -or [System.IO.File]::Exists($current)) {
            $attributes = [System.IO.File]::GetAttributes($current)
            if (($attributes -band [System.IO.FileAttributes]::ReparsePoint) -ne 0) {
                throw ('refusing to follow a reparse point: ' + $current)
            }
        }
        $parent = [System.IO.Path]::GetDirectoryName($current)
        if ($parent -eq $current) { break }
        $current = $parent
    }
}

function Set-FolderAcl {
    param([string]$Path, [string]$Spec)
    if (-not [System.IO.Directory]::Exists($Path)) { [void][System.IO.Directory]::CreateDirectory($Path) }
    $acl = New-Object System.Security.AccessControl.DirectorySecurity
    $acl.SetAccessRuleProtection($true, $false)
    foreach ($entry in ([string]$Spec -split ';')) {
        if ([string]::IsNullOrWhiteSpace($entry)) { continue }
        if ($entry -eq 'inheritance:protected') { continue }
        $pair = $entry -split ':'
        if ($pair.Count -ne 2) { throw ('bad ACL entry: ' + $entry) }
        $sid = New-Object System.Security.Principal.SecurityIdentifier($pair[0])
        $rule = New-Object System.Security.AccessControl.FileSystemAccessRule($sid, $pair[1], 'ContainerInherit,ObjectInherit', 'None', 'Allow')
        [void]$acl.AddAccessRule($rule)
    }
    Set-Acl -LiteralPath $Path -AclObject $acl
}

function Set-PrivateFolderAcl {
    param([string]$Path)
    Set-FolderAcl -Path $Path -Spec (Get-BackupAclSpec)
}

# The installed DLL sits in the apo folder and audiodg, which runs as LOCAL SERVICE, has to open
# it before it can host the effect. The grant is additive: whatever the folder held before is
# journalled as an SDDL string and put back byte for byte by rollback and by restore.
function Get-PathAclSddl {
    param([string]$Path)
    if ([string]::IsNullOrWhiteSpace($Path)) { return '' }
    if ((-not [System.IO.Directory]::Exists($Path)) -and (-not [System.IO.File]::Exists($Path))) { return '' }
    $acl = Get-Acl -LiteralPath $Path
    return $acl.GetSecurityDescriptorSddlForm([System.Security.AccessControl.AccessControlSections]::All)
}

function Get-FolderAclSddl {
    param([string]$Path)
    return (Get-PathAclSddl -Path $Path)
}

# Everything the folder holds, with each entry's own descriptor, so a rollback can put the
# machine back exactly: a folder descriptor alone never reached the children and left the
# LOCAL SERVICE entry on the installed DLL (row 506).
function Get-AclRecord {
    param([string]$Path)
    $record = [ordered]@{ Sddl = (Get-PathAclSddl -Path $Path); Children = @() }
    if ([string]::IsNullOrWhiteSpace([string]$record.Sddl)) { return $record }
    if (-not [System.IO.Directory]::Exists($Path)) { return $record }
    $root = [System.IO.Path]::GetFullPath($Path)
    $children = New-Object System.Collections.ArrayList
    foreach ($item in @(Get-ChildItem -LiteralPath $root -Recurse -Force -ErrorAction Stop)) {
        $relative = $item.FullName.Substring($root.Length).TrimStart('\')
        [void]$children.Add([ordered]@{ Path = $relative; Sddl = (Get-PathAclSddl -Path $item.FullName); Directory = [bool]$item.PSIsContainer })
    }
    $record.Children = @($children)
    return $record
}

# The restore is measured, not assumed. Measured on this machine 2026-12-04 and 2026-12-05:
# SetFileSecurityW writes the recorded ACEs verbatim but drops the DACL control flags the SDDL
# carries (D:AI came back as D:), and Set-Acl never returns the recorded flags either. So the
# descriptor is written with SetFileSecurityW first, and a descriptor whose header carries a
# flag is written a second time through SetNamedSecurityInfoW with that flag: P as protected
# with the recorded entries, AI as unprotected with the folder's own entries only, which lets
# the parent's inheritable entries apply again. Measured 2026-12-05 that writing the recorded
# INHERITED_ACE entries back is not stable (the system re-derives and reorders them). Anything
# that still differs is an error, not a shrug.

# The DACL pointer inside a converted security descriptor, or zero when it carries none.
function Get-DescriptorDacl {
    param([System.IntPtr]$Descriptor)
    $present = $false
    $dacl = [System.IntPtr]::Zero
    $defaulted = $false
    if (-not [LibreSpatial.AclRestore]::GetSecurityDescriptorDacl($Descriptor, [ref]$present, [ref]$dacl, [ref]$defaulted)) { return [System.IntPtr]::Zero }
    if (-not $present) { return [System.IntPtr]::Zero }
    return $dacl
}

# The recorded DACL without its inherited entries, in the SDDL form a descriptor is built from:
# the folder's own entries plus the auto-inherited header flag. Writing this unprotected lets
# the parent propagate its inheritable entries again instead of them being copied back as
# explicit ones (measured 2026-12-05 to be the only stable form).
function Get-ExplicitDaclSddl {
    param([string]$Sddl)
    $explicit = 'D:AI'
    foreach ($part in ($Sddl -split '(?=\()')) {
        if ($part -notmatch '^\(') { continue }
        $fields = ($part.TrimStart('(').TrimEnd(')') -split ';')
        if ($fields.Count -lt 6) { continue }
        if ($fields[1] -match 'ID') { continue }
        $explicit = $explicit + $part.TrimEnd(')') + ')'
    }
    return $explicit
}
function Set-PathAclSddl {
    param([string]$Path, [string]$Sddl, [switch]$Create)
    if ([string]::IsNullOrWhiteSpace($Sddl)) { return }
    if ((-not [System.IO.Directory]::Exists($Path)) -and (-not [System.IO.File]::Exists($Path))) {
        if (-not $Create) { throw ('the recorded ACL target is gone: ' + $Path) }
        [void][System.IO.Directory]::CreateDirectory($Path)
    }
    if (-not ('LibreSpatial.AclRestore' -as [type])) {
        Add-Type -Namespace LibreSpatial -Name AclRestore -MemberDefinition @'
[System.Runtime.InteropServices.DllImport("advapi32.dll", SetLastError = true, CharSet = System.Runtime.InteropServices.CharSet.Unicode)]
public static extern bool ConvertStringSecurityDescriptorToSecurityDescriptorW(string sddl, uint revision, out System.IntPtr descriptor, out uint size);
public const uint DaclSecurityInformation = 4;
public const uint ProtectedDaclSecurityInformation = 0x80000000;
public const uint UnprotectedDaclSecurityInformation = 0x20000000;
[System.Runtime.InteropServices.DllImport("advapi32.dll", SetLastError = true, CharSet = System.Runtime.InteropServices.CharSet.Unicode)]
public static extern bool SetFileSecurityW(string name, uint info, System.IntPtr descriptor);
[System.Runtime.InteropServices.DllImport("advapi32.dll", SetLastError = true)]
public static extern bool GetSecurityDescriptorDacl(System.IntPtr descriptor, out bool present, out System.IntPtr dacl, out bool defaulted);
[System.Runtime.InteropServices.DllImport("advapi32.dll", SetLastError = true, CharSet = System.Runtime.InteropServices.CharSet.Unicode)]
public static extern uint SetNamedSecurityInfoW(string name, uint objectType, uint securityInfo, System.IntPtr owner, System.IntPtr group, System.IntPtr dacl, System.IntPtr sacl);
// An SDDL cannot express an empty DACL ('D:' alone is not a valid descriptor), so a DACL that
// was entirely inherited is cleared binary: a present DACL with no entries, written unprotected
// so the parent's inheritable entries apply again. Measured byte-exact 2026-12-05.
public static uint ClearExplicitDacl(string path) {
    System.IntPtr acl = System.Runtime.InteropServices.Marshal.AllocHGlobal(8);
    try {
        System.Runtime.InteropServices.Marshal.WriteByte(acl, 0, 2);
        System.Runtime.InteropServices.Marshal.WriteByte(acl, 1, 0);
        System.Runtime.InteropServices.Marshal.WriteInt16(acl, 2, 8);
        System.Runtime.InteropServices.Marshal.WriteInt16(acl, 4, 0);
        System.Runtime.InteropServices.Marshal.WriteInt16(acl, 6, 0);
        return SetNamedSecurityInfoW(path, 1, DaclSecurityInformation | UnprotectedDaclSecurityInformation, System.IntPtr.Zero, System.IntPtr.Zero, acl, System.IntPtr.Zero);
    } finally { System.Runtime.InteropServices.Marshal.FreeHGlobal(acl); }
}
[System.Runtime.InteropServices.DllImport("kernel32.dll")]
public static extern System.IntPtr LocalFree(System.IntPtr handle);
'@
    }
    $descriptor = [System.IntPtr]::Zero
    $size = [uint32]0
    if (-not [LibreSpatial.AclRestore]::ConvertStringSecurityDescriptorToSecurityDescriptorW($Sddl, 1, [ref]$descriptor, [ref]$size)) {
        throw ('the recorded ACL is not a valid security descriptor: ' + $Sddl)
    }
    $daclFlags = ''
    $flagMatch = [regex]::Match($Sddl, 'D:([A-Za-z]*)')
    if ($flagMatch.Success) { $daclFlags = $flagMatch.Groups[1].Value }
    try {
        # DACL_SECURITY_INFORMATION (4), rung 1: write the recorded DACL verbatim.
        if (-not [LibreSpatial.AclRestore]::SetFileSecurityW($Path, [LibreSpatial.AclRestore]::DaclSecurityInformation, $descriptor)) {
            throw ('restoring the recorded ACL failed with win32 error ' + [System.Runtime.InteropServices.Marshal]::GetLastWin32Error())
        }
        if ((Get-PathAclSddl -Path $Path) -ceq $Sddl) { return }
        $restored = $false
        if ($daclFlags.Contains('P')) {
            # Rung 2, measured 2026-12-05: a protected descriptor comes back only when the
            # protected flag is set and the recorded entries are written back as they are.
            $dacl = Get-DescriptorDacl -Descriptor $descriptor
            if ($dacl -ne [System.IntPtr]::Zero) {
                $info = [LibreSpatial.AclRestore]::DaclSecurityInformation -bor [LibreSpatial.AclRestore]::ProtectedDaclSecurityInformation
                $code = [LibreSpatial.AclRestore]::SetNamedSecurityInfoW($Path, 1, $info, [System.IntPtr]::Zero, [System.IntPtr]::Zero, $dacl, [System.IntPtr]::Zero)
                if ($code -ne 0) { throw ('restoring the recorded ACL failed with win32 error ' + $code) }
                $restored = $true
            }
        } elseif ($daclFlags.Contains('AI')) {
            # Rung 3, measured 2026-12-05: an auto-inherited descriptor cannot be written back
            # verbatim (its entries carry INHERITED_ACE, which the system re-derives and
            # reorders). Write the folder's own entries and let the parent propagate again.
            $explicitSddl = Get-ExplicitDaclSddl -Sddl $Sddl
            if ($explicitSddl -eq 'D:AI') {
                # Entirely inherited: clear the DACL binary and let the parent propagate.
                $code = [LibreSpatial.AclRestore]::ClearExplicitDacl($Path)
                if ($code -ne 0) { throw ('restoring the recorded ACL failed with win32 error ' + $code) }
                $restored = $true
            } else {
            $explicit = [System.IntPtr]::Zero
            $explicitSize = [uint32]0
            if ([LibreSpatial.AclRestore]::ConvertStringSecurityDescriptorToSecurityDescriptorW($explicitSddl, 1, [ref]$explicit, [ref]$explicitSize)) {
                try {
                    $dacl = Get-DescriptorDacl -Descriptor $explicit
                    if ($dacl -ne [System.IntPtr]::Zero) {
                        $info = [LibreSpatial.AclRestore]::DaclSecurityInformation -bor [LibreSpatial.AclRestore]::UnprotectedDaclSecurityInformation
                        $code = [LibreSpatial.AclRestore]::SetNamedSecurityInfoW($Path, 1, $info, [System.IntPtr]::Zero, [System.IntPtr]::Zero, $dacl, [System.IntPtr]::Zero)
                        if ($code -ne 0) { throw ('restoring the recorded ACL failed with win32 error ' + $code) }
                        $restored = $true
                    }
                } finally {
                    if ($explicit -ne [System.IntPtr]::Zero) { [void][LibreSpatial.AclRestore]::LocalFree($explicit) }
                }
            }
            }
        }
        if ($restored -and ((Get-PathAclSddl -Path $Path) -ceq $Sddl)) { return }
        throw ('restoring the recorded ACL is not byte-exact: actual ' + (Get-PathAclSddl -Path $Path) + ' != recorded ' + $Sddl)
    } finally {
        if ($descriptor -ne [System.IntPtr]::Zero) { [void][LibreSpatial.AclRestore]::LocalFree($descriptor) }
    }
}

function Set-FolderAclSddl {
    param([string]$Path, [string]$Sddl)
    Set-PathAclSddl -Path $Path -Sddl $Sddl -Create
}

# Restores a folder and every child that was recorded with it, parents first so a child whose
# descriptor was auto-inherited is re-inherited from the folder that is already back.
function Restore-AclRecord {
    param([string]$Path, [string]$Sddl, $Children)
    if ([string]::IsNullOrWhiteSpace($Sddl)) {
        # Nothing was there before the install: remove what the install created, but only when
        # the folder is empty, and say so when it is not.
        if ([System.IO.Directory]::Exists($Path)) {
            $left = @([System.IO.Directory]::EnumerateFileSystemEntries($Path))
            if ($left.Count -eq 0) {
                [System.IO.Directory]::Delete($Path)
                Write-Host ('rollback: removed the folder the install created (' + $Path + ')')
            } else {
                Write-Host ('rollback: the folder did not exist before the install but still holds ' + $left.Count + ' item(s); left in place (' + $Path + ')')
            }
        }
        return
    }
    Set-PathAclSddl -Path $Path -Sddl $Sddl -Create
    $childList = @()
    if ($null -ne $Children) { $childList = @($Children) }
    foreach ($child in $childList) {
        $relative = [string]$child.Path
        if ([string]::IsNullOrWhiteSpace($relative)) { continue }
        $childPath = Join-Path -Path $Path -ChildPath $relative
        if ((-not [System.IO.Directory]::Exists($childPath)) -and (-not [System.IO.File]::Exists($childPath))) { continue }
        Set-PathAclSddl -Path $childPath -Sddl ([string]$child.Sddl)
    }
}

# A file the engine still hosts cannot be deleted; the ACL is the part the install granted, so
# the LOCAL SERVICE entries are taken out and everything else is left alone.
function Remove-ServiceAce {
    param([string]$Path)
    $sddl = Get-PathAclSddl -Path $Path
    if ([string]::IsNullOrWhiteSpace($sddl)) { return 0 }
    $daclStart = $sddl.IndexOf('D:')
    if ($daclStart -lt 0) { return 0 }
    $head = $sddl.Substring(0, $daclStart)
    $parts = $sddl.Substring($daclStart) -split '\('
    $kept = New-Object System.Collections.ArrayList
    $removed = 0
    for ($index = 1; $index -lt $parts.Count; $index++) {
        $part = $parts[$index].TrimEnd(')')
        if ($part -match ';;;(LS|S-1-5-19)$') { $removed = $removed + 1; continue }
        [void]$kept.Add('(' + $part + ')')
    }
    if ($removed -eq 0) { return 0 }
    Set-PathAclSddl -Path $Path -Sddl ($head + $parts[0] + ($kept -join ''))
    return $removed
}

function Remove-InstalledDll {
    param([string]$InstallDir, [string]$DllName, [string]$Existed = '', [string]$Sddl = '')
    if ([string]::IsNullOrWhiteSpace($DllName)) { return 'missing' }
    $target = Join-Path -Path $InstallDir -ChildPath $DllName
    [void](Unregister-ApoDll -InstallDir $InstallDir -DllName $DllName)
    if (-not [System.IO.File]::Exists($target)) { return 'missing' }
    if ($Existed -eq 'True') {
        if (-not [string]::IsNullOrWhiteSpace($Sddl)) { Set-PathAclSddl -Path $target -Sddl $Sddl }
        Write-Host ('rollback: the DLL existed before the install and was left in place (' + $target + ')')
        return 'kept'
    }
    try {
        [System.IO.File]::Delete($target)
        return 'deleted'
    } catch {
        $stripped = Remove-ServiceAce -Path $target
        Write-Host ('rollback: could not delete ' + $target + ' (' + $_.Exception.Message + '); LOCAL SERVICE entries removed: ' + $stripped)
        return 'locked'
    }
}

function Grant-ServiceFolderRead {
    param([string]$Path)
    if (-not [System.IO.Directory]::Exists($Path)) { [void][System.IO.Directory]::CreateDirectory($Path) }
    $sid = New-Object System.Security.Principal.SecurityIdentifier($LocalServiceSid)
    $rule = New-Object System.Security.AccessControl.FileSystemAccessRule($sid, 'ReadAndExecute', 'ContainerInherit,ObjectInherit', 'None', 'Allow')
    $acl = Get-Acl -LiteralPath $Path
    $acl.AddAccessRule($rule)
    Set-Acl -LiteralPath $Path -AclObject $acl
}
# audiodg runs as LOCAL SERVICE and cannot load a module it may not read: on this machine the
# engine silently skipped an unreadable module before the installer granted the folder (rows
# 444-446). The installer's own grant names the service SID directly; the other SIDs below are
# the groups the platform documents for that account, so a folder under a normal system ACL is
# accepted and a folder narrowed to SYSTEM and Administrators is not. A token dump of a running
# LOCAL SERVICE process was attempted on 2026-12-05 and refused (not elevated), so the group list
# is the documented one, not a measured token.
function Get-ServiceReadSids {
    return @('S-1-5-19', 'S-1-1-0', 'S-1-5-11', 'S-1-5-32-545')
}

# Returns @{ Ok = $true/false; Reason = ... } for the folder that holds the file.
function Get-ServiceFolderRead {
    param([string]$Path)
    if ([string]::IsNullOrWhiteSpace($Path)) { return @{ Ok = $false; Reason = 'no path' } }
    $folder = $Path
    if (-not [System.IO.Directory]::Exists($folder)) { $folder = [System.IO.Path]::GetDirectoryName($Path) }
    if ([string]::IsNullOrWhiteSpace($folder) -or (-not [System.IO.Directory]::Exists($folder))) {
        return @{ Ok = $false; Reason = 'the folder does not exist: ' + $Path }
    }
    $readers = @(Get-ServiceReadSids)
    try { $acl = Get-Acl -LiteralPath $folder } catch { return @{ Ok = $false; Reason = $_.Exception.Message } }
    $found = New-Object System.Collections.ArrayList
    foreach ($rule in $acl.Access) {
        if ([string]$rule.AccessControlType -ne 'Allow') { continue }
        # FILE_READ_DATA is the low bit of every read, read-and-execute and full-control mask.
        if ((([int64]$rule.FileSystemRights) -band 1) -ne 1) { continue }
        $sidValue = ''
        try { $sidValue = $rule.IdentityReference.Translate([System.Security.Principal.SecurityIdentifier]).Value } catch { $sidValue = '' }
        if (($sidValue.Length -gt 0) -and ($readers -contains $sidValue) -and (-not $found.Contains($sidValue))) { [void]$found.Add($sidValue) }
    }
    if ($found.Count -gt 0) { return @{ Ok = $true; Reason = (@($found) -join ',') } }
    return @{ Ok = $false; Reason = 'no read entry for LOCAL SERVICE or a group it carries (' + ($folder) + ')' }
}

function Assert-AdminFolderOwner {
    param([string]$Path, [string]$OwnerSid = '')
    $ownerText = $OwnerSid
    if ([string]::IsNullOrWhiteSpace($ownerText)) { $ownerText = [string](Get-Acl -LiteralPath $Path).Owner }
    $ownerValue = ''
    try { $ownerValue = (New-Object System.Security.Principal.SecurityIdentifier($ownerText)).Value } catch { $ownerValue = '' }
    if ($ownerValue -eq '') {
        try { $ownerValue = (New-Object System.Security.Principal.NTAccount($ownerText)).Translate([System.Security.Principal.SecurityIdentifier]).Value } catch { $ownerValue = '' }
    }
    if (($ownerValue -ne $SystemSid) -and ($ownerValue -ne $AdminsSid)) {
        throw ('refusing to use ' + $Path + ': it is not owned by SYSTEM or Administrators (owner ' + $ownerText + ')')
    }
}

function Initialize-ProductFolders {
    param([string]$Root, [string]$Backup, [string]$Apo)
    $folders = @($Root, $Backup, $Apo)
    foreach ($folder in $folders) {
        if ([string]::IsNullOrWhiteSpace($folder)) { throw 'a product folder path is empty' }
        Assert-NoReparsePoint -Path $folder
        if ([System.IO.Directory]::Exists($folder)) {
            Assert-AdminFolderOwner -Path $folder
        } else {
            [void][System.IO.Directory]::CreateDirectory($folder)
        }
    }
    # Children first: once the root is protected a standard user cannot create below it.
    for ($index = $folders.Count - 1; $index -ge 0; $index = $index - 1) {
        Set-FolderAcl -Path $folders[$index] -Spec (Get-BackupAclSpec)
    }
}

function New-BackupPath {
    param([string]$Root, [string]$DeviceKey, [datetime]$When)
    if ([string]::IsNullOrWhiteSpace($Root)) { $Root = $BackupRootDefault }
    if ($null -eq $When -or $When -eq [datetime]::MinValue) { $When = (Get-Date).ToUniversalTime() }
    $stamp = $When.ToUniversalTime().ToString('yyyyMMddTHHmmssZ')
    $deviceDir = Join-Path -Path $Root -ChildPath $DeviceKey
    $candidate = Join-Path -Path $deviceDir -ChildPath $stamp
    $suffix = 0
    while (Test-Path -LiteralPath $candidate) {
        $suffix = $suffix + 1
        $candidate = Join-Path -Path $deviceDir -ChildPath ($stamp + '-' + $suffix)
    }
    return $candidate
}

function Save-Backup {
    param([string]$Root, [string]$DeviceKey, [string]$FxKey, [string]$SlotName, $SlotValues, [bool]$ModePresent = $true, [bool]$ProductKeyPresent = $true)
    $path = New-BackupPath -Root $Root -DeviceKey $DeviceKey
    if ([System.IO.Directory]::Exists($path)) { throw ('backup folder already exists: ' + $path) }
    [void][System.IO.Directory]::CreateDirectory($path)
    Set-PrivateFolderAcl -Path $path
    if (-not [string]::IsNullOrWhiteSpace($FxKey)) {
        $regFile = Join-Path -Path $path -ChildPath 'FxProperties.reg'
        $sub = ConvertTo-RegSubPath -Path $FxKey
        & reg.exe export ('HKLM\' + $sub) $regFile /y | Out-Null
        if ($LASTEXITCODE -ne 0) { throw ('registry export failed: ' + $FxKey) }
    }
    $values = [ordered]@{}
    foreach ($name in $SlotOrder) {
        $current = Get-Prop -InputObject $SlotValues -Name $name
        if ($null -ne $current) { $values[$name] = @($current) }
    }
    $state = [ordered]@{
        device = $DeviceKey
        created = (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ')
        fxKey = $FxKey
        slot = $SlotName
        modePresent = $ModePresent
        # Restore may only delete the product key when the install created it; the backup is the
        # only record that survives the install.
        productKeyPresent = $ProductKeyPresent
        values = $values
    }
    $stateFile = Join-Path -Path $path -ChildPath 'state.json'
    $json = $state | ConvertTo-Json -Depth 6
    [System.IO.File]::WriteAllText($stateFile, $json, (New-Object System.Text.UTF8Encoding($false)))
    return $path
}

function Format-OriginalRecord {
    param([string]$SlotName, [string]$Displaced, [string]$BackupPath, [string]$DllName, [string]$FxKey)
    return ((@($SlotName, $Displaced, $BackupPath, $DllName, $FxKey)) -join '|')
}

function Read-OriginalRecord {
    param([string]$Text)
    $record = [ordered]@{ slot = ''; displaced = ''; backup = ''; dll = ''; fxKey = '' }
    if ([string]::IsNullOrWhiteSpace($Text)) { return $record }
    $parts = $Text -split '\|'
    if ($parts.Count -ge 1) { $record.slot = $parts[0] }
    if ($parts.Count -ge 2) { $record.displaced = $parts[1] }
    if ($parts.Count -ge 3) { $record.backup = $parts[2] }
    if ($parts.Count -ge 4) { $record.dll = $parts[3] }
    if ($parts.Count -ge 5) { $record.fxKey = $parts[4] }
    return $record
}

function Get-OriginalRecords {
    $records = [ordered]@{}
    if (-not (Test-Path -LiteralPath $ProductKey)) { return $records }
    $item = $null
    try { $item = Get-ItemProperty -LiteralPath $ProductKey -ErrorAction Stop } catch { return $records }
    if ($null -eq $item) { return $records }
    foreach ($property in $item.PSObject.Properties) {
        $name = [string]$property.Name
        if ($name.StartsWith($RecordPrefix + '\')) {
            $records[$name.Substring($RecordPrefix.Length + 1)] = [string]$property.Value
        }
    }
    return $records
}

function Get-SlotValueName {
    param([string]$SlotName)
    return ($FxGuid + ',' + [string]$SlotIndex[$SlotName])
}

function Get-SlotValues {
    param([string]$FxKey, [string]$SlotName)
    if ([string]::IsNullOrWhiteSpace($FxKey)) { return $null }
    if (-not $SlotIndex.ContainsKey($SlotName)) { return $null }
    $valueName = Get-SlotValueName -SlotName $SlotName
    $item = $null
    try { $item = Get-ItemProperty -LiteralPath $FxKey -ErrorAction Stop } catch { return $null }
    if ($null -eq $item) { return $null }
    $property = $item.PSObject.Properties[$valueName]
    if ($null -eq $property) { return $null }
    # Wrap the pipeline in @(): one surviving value is a scalar, and a scalar has no Count under
    # Set-StrictMode -Version Latest, which RunAction sets before it calls this script (review I1).
    $values = @(@($property.Value) | Where-Object { -not [string]::IsNullOrWhiteSpace([string]$_) })
    if ($values.Count -eq 0) { return $null }
    return @($values)
}

function Get-ModeSetValueName {
    param([string]$SlotName)
    if (-not $SlotIndex.ContainsKey($SlotName)) { throw ('unknown slot: ' + $SlotName) }
    return ($ModeGuid + ',' + [string]$SlotIndex[$SlotName])
}

function Get-ModeSetPresent {
    param([string]$FxKey, [string]$SlotName)
    if ([string]::IsNullOrWhiteSpace($FxKey)) { return $false }
    $item = $null
    try { $item = Get-ItemProperty -LiteralPath $FxKey -ErrorAction Stop } catch { return $false }
    if ($null -eq $item) { return $false }
    return ($null -ne $item.PSObject.Properties[(Get-ModeSetValueName -SlotName $SlotName)])
}

function Get-LadderSlot {
    param($SlotValues)
    foreach ($name in $SlotOrder) {
        $values = Get-Prop -InputObject $SlotValues -Name $name
        if ($null -eq $values) { continue }
        $present = @(@($values) | Where-Object { -not [string]::IsNullOrWhiteSpace([string]$_) })
        if ($present.Count -gt 0) { return $name }
    }
    return ''
}

function Get-OurSlotNames {
    param($SlotValues, [string]$ClsidArg)
    $names = New-Object System.Collections.ArrayList
    $wanted = ([string]$ClsidArg).Trim()
    if ($wanted.Length -eq 0) { return @() }
    foreach ($name in $SlotOrder) {
        $values = Get-Prop -InputObject $SlotValues -Name $name
        if ($null -eq $values) { continue }
        foreach ($value in @($values)) {
            if (([string]$value).Trim() -ieq $wanted) {
                [void]$names.Add($name)
                break
            }
        }
    }
    return @($names.ToArray())
}

function Test-InstallPrecondition {
    param($SlotValues, [string]$ClsidArg, [string]$LadderSlot)
    $holders = @(Get-OurSlotNames -SlotValues $SlotValues -ClsidArg $ClsidArg)
    if ($holders.Count -gt 0) {
        return (New-Precondition -Ok $false -Reason ('our CLSID is already registered in ' + ($holders -join ',')))
    }
    if ([string]::IsNullOrWhiteSpace($LadderSlot)) {
        return (New-Precondition -Ok $false -Reason 'no effect slot holds an effect on the target endpoint')
    }
    $current = Get-Prop -InputObject $SlotValues -Name $LadderSlot
    $count = 0
    if ($null -ne $current) { $count = @(@($current) | Where-Object { -not [string]::IsNullOrWhiteSpace([string]$_) }).Count }
    if ($count -eq 0) {
        return (New-Precondition -Ok $false -Reason ('slot ' + $LadderSlot + ' holds no effect'))
    }
    return (New-Precondition -Ok $true -Reason '')
}

function Get-FxKey {
    param([string]$EndpointGuid)
    if ([string]::IsNullOrWhiteSpace($EndpointGuid)) { return $null }
    $root = $RenderRoot.TrimEnd('\')
    $direct = $root + '\' + $EndpointGuid
    if (Test-Path -LiteralPath $direct) { return ($direct + '\FxProperties') }
    $children = @(Get-ChildItem -LiteralPath $RenderRoot -ErrorAction SilentlyContinue)
    foreach ($child in $children) {
        if ([string]$child.PSChildName -ieq $EndpointGuid) {
            return ($root + '\' + [string]$child.PSChildName + '\FxProperties')
        }
    }
    return $null
}

function Get-Endpoints {
    $typeName = 'LibreSpatialApo.AudioEndpoints'
    if (-not ($typeName -as [type])) {
        $source = @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;

namespace LibreSpatialApo
{
    [ComImport, Guid("BCDE0395-E52F-467C-8E3D-C4579291692E")]
    public class MMDeviceEnumeratorComObject
    {
    }

    [Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    public interface IMMDeviceEnumerator
    {
        [PreserveSig] int EnumAudioEndpoints(int dataFlow, int stateMask, out IMMDeviceCollection devices);
        [PreserveSig] int GetDefaultAudioEndpoint(int dataFlow, int role, out IMMDevice device);
        [PreserveSig] int GetDevice([MarshalAs(UnmanagedType.LPWStr)] string id, out IMMDevice device);
        [PreserveSig] int RegisterEndpointNotificationCallback(IntPtr client);
        [PreserveSig] int UnregisterEndpointNotificationCallback(IntPtr client);
    }

    [Guid("0BD7A1BE-7A1A-44DB-8397-CC5392387B5E"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    public interface IMMDeviceCollection
    {
        [PreserveSig] int GetCount(out int count);
        [PreserveSig] int Item(int index, out IMMDevice device);
    }

    [Guid("D666063F-1587-4E43-81F1-B948E807363F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    public interface IMMDevice
    {
        [PreserveSig] int Activate(ref Guid iid, int clsCtx, IntPtr activationParams, [MarshalAs(UnmanagedType.IUnknown)] out object iface);
        [PreserveSig] int OpenPropertyStore(int access, out IPropertyStore properties);
        [PreserveSig] int GetId([MarshalAs(UnmanagedType.LPWStr)] out string id);
        [PreserveSig] int GetState(out int state);
    }

    [Guid("886D8EEB-8CF2-4446-8D02-CDBA1DBDCF99"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    public interface IPropertyStore
    {
        [PreserveSig] int GetCount(out int count);
        [PreserveSig] int GetAt(int index, out PROPERTYKEY key);
        [PreserveSig] int GetValue(ref PROPERTYKEY key, out PROPVARIANT value);
        [PreserveSig] int SetValue(ref PROPERTYKEY key, ref PROPVARIANT value);
        [PreserveSig] int Commit();
    }

    [StructLayout(LayoutKind.Sequential, Pack = 4)]
    public struct PROPERTYKEY
    {
        public Guid fmtid;
        public int pid;
    }

    [StructLayout(LayoutKind.Explicit)]
    public struct PROPVARIANT
    {
        [FieldOffset(0)] public short vt;
        [FieldOffset(2)] public short reserved1;
        [FieldOffset(4)] public short reserved2;
        [FieldOffset(6)] public short reserved3;
        [FieldOffset(8)] public IntPtr pointerValue;
    }

    public static class AudioEndpoints
    {
        private const int StoreRead = 0;
        private const int StateActive = 1;
        private const int FlowRender = 0;
        private const int RoleConsole = 0;
        private const short TypeString = 31;

        [DllImport("ole32.dll")]
        private static extern int PropVariantClear(ref PROPVARIANT value);

        private static IMMDeviceEnumerator CreateEnumerator()
        {
            return (IMMDeviceEnumerator)(new MMDeviceEnumeratorComObject());
        }

        public static string DefaultRenderId()
        {
            IMMDeviceEnumerator enumerator = CreateEnumerator();
            IMMDevice device = null;
            int hr = enumerator.GetDefaultAudioEndpoint(FlowRender, RoleConsole, out device);
            if (hr != 0 || device == null) { return ""; }
            string id = "";
            device.GetId(out id);
            Marshal.ReleaseComObject(device);
            return id == null ? "" : id;
        }

        public static string[] RenderIds()
        {
            List<string> ids = new List<string>();
            IMMDeviceEnumerator enumerator = CreateEnumerator();
            IMMDeviceCollection collection = null;
            int hr = enumerator.EnumAudioEndpoints(FlowRender, StateActive, out collection);
            if (hr != 0 || collection == null) { return ids.ToArray(); }
            int count = 0;
            collection.GetCount(out count);
            for (int i = 0; i < count; i++)
            {
                IMMDevice device = null;
                if (collection.Item(i, out device) != 0 || device == null) { continue; }
                string id = "";
                device.GetId(out id);
                if (!String.IsNullOrEmpty(id)) { ids.Add(id); }
                Marshal.ReleaseComObject(device);
            }
            Marshal.ReleaseComObject(collection);
            return ids.ToArray();
        }

        public static string Property(string deviceId, Guid fmtid, int pid)
        {
            IMMDeviceEnumerator enumerator = CreateEnumerator();
            IMMDevice device = null;
            if (enumerator.GetDevice(deviceId, out device) != 0 || device == null) { return ""; }
            IPropertyStore store = null;
            string result = "";
            if (device.OpenPropertyStore(StoreRead, out store) == 0 && store != null)
            {
                PROPERTYKEY key = new PROPERTYKEY();
                key.fmtid = fmtid;
                key.pid = pid;
                PROPVARIANT value = new PROPVARIANT();
                if (store.GetValue(ref key, out value) == 0 && value.vt == TypeString && value.pointerValue != IntPtr.Zero)
                {
                    result = Marshal.PtrToStringUni(value.pointerValue);
                    PropVariantClear(ref value);
                }
                Marshal.ReleaseComObject(store);
            }
            Marshal.ReleaseComObject(device);
            return result == null ? "" : result;
        }
    }
}
'@
        Add-Type -TypeDefinition $source -Language CSharp | Out-Null
    }

    $list = New-Object System.Collections.ArrayList
    $defaultId = ''
    try { $defaultId = [LibreSpatialApo.AudioEndpoints]::DefaultRenderId() } catch { $defaultId = '' }
    $ids = @()
    try { $ids = @([LibreSpatialApo.AudioEndpoints]::RenderIds()) } catch { $ids = @() }
    $endpointGuidKey = [guid]::Parse('1da5d803-d492-4edd-8c23-e0c0ffee7f0e')
    $nameKey = [guid]::Parse('a45c254e-df1c-4efd-8020-67d146a850e0')
    foreach ($id in $ids) {
        $guid = ''
        try { $guid = [string][LibreSpatialApo.AudioEndpoints]::Property($id, $endpointGuidKey, 4) } catch { $guid = '' }
        if ([string]::IsNullOrWhiteSpace($guid)) { $guid = Get-DeviceKey -Id $id }
        $name = ''
        try { $name = [string][LibreSpatialApo.AudioEndpoints]::Property($id, $nameKey, 14) } catch { $name = '' }
        $fxKey = $null
        try { $fxKey = Get-FxKey -EndpointGuid $guid } catch { $fxKey = $null }
        $entry = New-Object psobject -Property @{
            Id = [string]$id
            Guid = ([string]$guid).Trim()
            Name = $name
            Default = ([string]$id -eq $defaultId)
            FxKey = $fxKey
        }
        [void]$list.Add($entry)
    }
    return @($list.ToArray())
}

function Resolve-TargetEndpoint {
    param([string]$EndpointGuidArg = '', [string]$EnvironmentValue = '', $Endpoints)
    $pinned = ''
    $source = 'default'
    if (-not [string]::IsNullOrWhiteSpace($EndpointGuidArg)) {
        $pinned = $EndpointGuidArg.Trim()
        $source = 'command line'
    } elseif (-not [string]::IsNullOrWhiteSpace($EnvironmentValue)) {
        $pinned = $EnvironmentValue.Trim()
        $source = 'TARGET_ENDPOINT'
    }
    if ([string]::IsNullOrWhiteSpace($pinned)) {
        foreach ($endpoint in @($Endpoints)) {
            if ($endpoint.Default) { return (New-TargetChoice -Endpoint $endpoint -Source 'default' -Wanted '') }
        }
        return (New-TargetChoice -Endpoint $null -Source 'default' -Wanted '')
    }
    $wanted = Get-DeviceKey -Id $pinned
    foreach ($endpoint in @($Endpoints)) {
        if ((Get-DeviceKey -Id $endpoint.Guid) -eq $wanted) { return (New-TargetChoice -Endpoint $endpoint -Source $source -Wanted $pinned) }
        if ((Get-DeviceKey -Id $endpoint.Id) -eq $wanted) { return (New-TargetChoice -Endpoint $endpoint -Source $source -Wanted $pinned) }
    }
    return (New-TargetChoice -Endpoint $null -Source $source -Wanted $pinned)
}

function Resolve-RepointRecord {
    param([string]$EndpointGuidArg = '', [string]$EnvironmentValue = '', $Records)
    $keys = @()
    if ($null -ne $Records) { $keys = @($Records.Keys) }
    $pinned = ''
    $source = 'install record'
    if (-not [string]::IsNullOrWhiteSpace($EndpointGuidArg)) {
        $pinned = $EndpointGuidArg.Trim()
        $source = 'command line'
    } elseif (-not [string]::IsNullOrWhiteSpace($EnvironmentValue)) {
        $pinned = $EnvironmentValue.Trim()
        $source = 'TARGET_ENDPOINT'
    }
    if ($keys.Count -eq 0) {
        return (New-RepointChoice -Ok $false -DeviceKey '' -Record '' -Source $source -Reason ('no install record under ' + $ProductKeyName + '; a fresh install uses Apply'))
    }
    if ([string]::IsNullOrWhiteSpace($pinned)) {
        if ($keys.Count -gt 1) {
            return (New-RepointChoice -Ok $false -DeviceKey '' -Record '' -Source $source -Reason ('more than one recorded device (' + ($keys -join ', ') + '); pin one with -EndpointGuid'))
        }
        $only = [string]$keys[0]
        return (New-RepointChoice -Ok $true -DeviceKey $only -Record ([string]$Records[$only]) -Source $source -Reason '')
    }
    $wanted = Get-DeviceKey -Id $pinned
    foreach ($key in $keys) {
        if ((Get-DeviceKey -Id ([string]$key)) -eq $wanted) {
            return (New-RepointChoice -Ok $true -DeviceKey ([string]$key) -Record ([string]$Records[$key]) -Source $source -Reason '')
        }
    }
    return (New-RepointChoice -Ok $false -DeviceKey '' -Record '' -Source $source -Reason ('no install record for endpoint ' + $pinned + ' (from ' + $source + ')'))
}

function Get-VersionedDllName {
    param([string]$FileName, [string]$Version)
    $base = ''
    if (-not [string]::IsNullOrWhiteSpace($FileName)) { $base = [System.IO.Path]::GetFileNameWithoutExtension($FileName) }
    if ([string]::IsNullOrWhiteSpace($base)) { $base = $DllBaseName }
    $clean = [regex]::Replace([string]$Version, '[^0-9.]', '')
    if ([string]::IsNullOrWhiteSpace($clean)) { $clean = '0.0.0.0' }
    return ($base + '-' + $clean + '.dll')
}

function Test-AttributedDll {
    param([string]$Path)
    if ([string]::IsNullOrWhiteSpace($Path)) { return $false }
    $name = ''
    try { $name = [System.IO.Path]::GetFileName(([string]$Path).Trim('"')) } catch { $name = '' }
    if ($name -match '^LibreSpatialApo(-\d+(\.\d+){1,3})?\.dll$') { return $true }
    return $false
}

function Get-ClsidAttribution {
    param([string]$ServerPath)
    if ([string]::IsNullOrWhiteSpace($ServerPath)) { return 'absent' }
    if (Test-AttributedDll -Path $ServerPath) { return 'ours' }
    return 'foreign'
}

function Remove-AttributedClsid {
    param([string]$ClsidArg)
    $clsidKey = 'HKLM:\SOFTWARE\Classes\CLSID\' + $ClsidArg
    $inprocKey = $clsidKey + '\InprocServer32'
    if (-not (Test-Path -LiteralPath $inprocKey)) { return 'missing' }
    $serverPath = [string](Get-RegValue -Path $inprocKey -Name '')
    $attribution = Get-ClsidAttribution -ServerPath $serverPath
    if ($attribution -ne 'ours') { return 'kept (' + $attribution + ')' }
    & reg.exe delete ('HKLM\SOFTWARE\Classes\CLSID\' + $ClsidArg) /f | Out-Null
    if ($LASTEXITCODE -ne 0) { throw ('could not delete ' + $clsidKey) }
    return 'deleted'
}

# The installed name is versioned, and Apply has to know it before the copy: whether the file was
# already there decides between deleting it and putting its own ACL back on rollback.
function Get-InstalledDllName {
    param([string]$Source)
    if ([string]::IsNullOrWhiteSpace($Source)) { throw 'no DLL path given (-DllPath)' }
    if (-not (Test-Path -LiteralPath $Source)) { throw ('DLL not found: ' + $Source) }
    $version = ''
    try { $version = [string]([System.Diagnostics.FileVersionInfo]::GetVersionInfo($Source)).FileVersion } catch { $version = '' }
    if ([string]::IsNullOrWhiteSpace($version)) {
        try { $version = [string]([System.Reflection.AssemblyName]::GetAssemblyName($Source)).Version } catch { $version = '' }
    }
    return (Get-VersionedDllName -FileName ([System.IO.Path]::GetFileName($Source)) -Version $version)
}

function Register-ApoDll {
    param([string]$Source, [string]$InstallDir)
    $name = Get-InstalledDllName -Source $Source
    [void][System.IO.Directory]::CreateDirectory($InstallDir)
    $target = Join-Path -Path $InstallDir -ChildPath $name
    Copy-Item -LiteralPath $Source -Destination $target -Force
    [void](Register-InstalledDll -Path $target)
    return $name
}

function Register-InstalledDll {
    param([string]$Path)
    if ([string]::IsNullOrWhiteSpace($Path)) { throw 'no DLL path given (-DllPath)' }
    if (-not [System.IO.File]::Exists($Path)) { throw ('DLL not found: ' + $Path) }
    $regsvr = Join-Path -Path $env:SystemRoot -ChildPath 'System32\regsvr32.exe'
    $process = Start-Process -FilePath $regsvr -ArgumentList @('/s', ('"' + $Path + '"')) -PassThru -Wait
    if ($process.ExitCode -ne 0) { throw ('regsvr32 failed with ' + $process.ExitCode + ' for ' + $Path) }
    return $Path
}

function Unregister-ApoDll {
    param([string]$InstallDir, [string]$DllName)
    if ([string]::IsNullOrWhiteSpace($DllName)) { return 'missing' }
    $target = Join-Path -Path $InstallDir -ChildPath $DllName
    if (-not (Test-Path -LiteralPath $target)) { return 'missing' }
    $regsvr = Join-Path -Path $env:SystemRoot -ChildPath 'System32\regsvr32.exe'
    $process = Start-Process -FilePath $regsvr -ArgumentList @('/u', '/s', ('"' + $target + '"')) -PassThru -Wait
    if ($process.ExitCode -ne 0) { throw ('regsvr32 /u failed with ' + $process.ExitCode + ' for ' + $target) }
    return 'unregistered'
}

function Write-ConfigFile {
    param([string]$Path)
    if (Test-Path -LiteralPath $Path) { return 'kept' }
    $parent = Split-Path -Path $Path -Parent
    if (-not [string]::IsNullOrWhiteSpace($parent)) {
        Assert-NoReparsePoint -Path $parent
        [void][System.IO.Directory]::CreateDirectory($parent)
    }
    $text = $ConfigText
    $temporary = $Path + '.tmp-' + [guid]::NewGuid().ToString('N')
    [System.IO.File]::WriteAllText($temporary, $text, (New-Object System.Text.UTF8Encoding($false)))
    if (Test-Path -LiteralPath $Path) {
        Remove-Item -LiteralPath $temporary -Force
        return 'kept'
    }
    Move-Item -LiteralPath $temporary -Destination $Path
    return 'created'
}

function Get-ConsentValue {
    param([string]$EnvironmentValue)
    if ([string]$EnvironmentValue -eq '1') { return '1' }
    return ''
}

function Get-ApplyGate {
    param([switch]$Unsigned, [string]$Consent = '', [bool]$IsAdmin = $false)
    if (-not $IsAdmin) { return $ExitElevationRefused }
    if ($Unsigned -and ($Consent -ne '1')) { return $ExitDeclined }
    return 0
}

function Get-GuardValue {
    $value = Get-RegValue -Path $GuardKey -Name $GuardValue
    if ($null -eq $value) { return $GuardAbsent }
    return [string]$value
}

function Save-GuardRecord {
    param([string]$CurrentValue)
    $existing = Get-RegValue -Path $ProductKey -Name $GuardValue
    if ($null -ne $existing) { return [string]$existing }
    Set-StringValue -Path $ProductKey -Name $GuardValue -Value ([string]$CurrentValue)
    return [string]$CurrentValue
}

function Restore-Guard {
    param([string]$Recorded)
    if ([string]::IsNullOrWhiteSpace($Recorded) -or ($Recorded -eq $GuardAbsent)) {
        [void](Remove-Value -Path $GuardKey -Name $GuardValue)
        return 'removed'
    }
    # The audio key holds a DWORD; writing the record back as a string leaves the signature
    # check off with a value the service does not read (review I8).
    $numeric = 0
    if (-not [int]::TryParse($Recorded, [ref]$numeric)) {
        throw ('the recorded audio guard is not a number: ' + $Recorded)
    }
    Set-DwordValue -Path $GuardKey -Name $GuardValue -Value ([uint32]$numeric)
    return 'restored'
}

function Write-EndpointValue {
    param([string]$Path, [string]$Name, [string]$Value, $Journal = $null)
    # The package reads this back through a registry search, so an upgrade knows which device
    # to repoint without the caller passing TARGET_ENDPOINT again (review U2).
    Set-StringValue -Path $Path -Name $Name -Value $Value
    if ($null -ne $Journal) { [void]$Journal.Add(@{ Kind = 'value'; Path = $Path; Name = $Name; Value = '' }) }
}

function Restore-GuardFromRecord {
    $recorded = Get-RegValue -Path $ProductKey -Name $GuardValue
    if ($null -eq $recorded) { return 'none' }
    return (Restore-Guard -Recorded ([string]$recorded))
}

function Invoke-Sc {
    param([string[]]$Arguments)
    $sc = Join-Path -Path $env:SystemRoot -ChildPath 'System32\sc.exe'
    $process = Start-Process -FilePath $sc -ArgumentList $Arguments -PassThru -Wait -WindowStyle Hidden
    return [int]$process.ExitCode
}

function Get-AudioServiceState {
    $sc = Join-Path -Path $env:SystemRoot -ChildPath 'System32\sc.exe'
    $output = & $sc query audiosrv 2>$null
    foreach ($line in @($output)) {
        if ([string]$line -match 'STATE\s*:\s*\d+\s+([A-Z_]+)') { return $Matches[1] }
    }
    return 'UNKNOWN'
}

function Wait-AudioServiceStopped {
    param([int]$TimeoutSeconds = 30)
    # `sc stop` returns before the service has stopped; starting it in that window fails with
    # 1056 (review I9). Poll until the service reports STOPPED, and treat a timeout as an error.
    $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    while ((Get-Date) -lt $deadline) {
        if ((Get-AudioServiceState) -eq 'STOPPED') { return }
        Start-Sleep -Milliseconds 250
    }
    throw ('audiosrv did not stop within ' + $TimeoutSeconds + ' seconds')
}

function Restart-AudioService {
    param([switch]$NoRestart)
    if ($NoRestart) {
        Write-Host 'audiosrv: restart skipped (-NoRestart)'
        return
    }
    [void](Invoke-Sc -Arguments @('stop', 'audiosrv'))
    Wait-AudioServiceStopped
    $startCode = Invoke-Sc -Arguments @('start', 'audiosrv')
    if ($startCode -ne 0) {
        throw ('audiosrv failed to start (sc start exit ' + $startCode + ')')
    }
    Write-Host 'audiosrv: restarted'
}

function Invoke-WithRestart {
    param([scriptblock]$Body, [switch]$NoRestart)
    $failure = $null
    try {
        & $Body
    } catch {
        $failure = $_
    } finally {
        Restart-AudioService -NoRestart:$NoRestart
    }
    if ($null -ne $failure) { throw $failure }
}

function Undo-Journal {
    param($Journal)
    if ($null -eq $Journal) { return }
    for ($index = $Journal.Count - 1; $index -ge 0; $index--) {
        $step = $Journal[$index]
        try {
            switch ($step.Kind) {
                'slot' {
                    Restore-SlotValue -FxKey $step.Path -Name $step.Name -Values $step.Values -ValueKind $step.ValueKind
                }
                'value' {
                    if ([string]::IsNullOrEmpty($step.Value)) {
                        [void](Remove-Value -Path $step.Path -Name $step.Name)
                    } else {
                        Set-StringValue -Path $step.Path -Name $step.Name -Value $step.Value
                    }
                }
                'guard' {
                    # Same rule as Restore-Guard: the audio key is a DWORD, and a value that
                    # was absent before the install must be absent again (review F-WP10-3).
                    [void](Restore-Guard -Recorded ([string]$step.Value))
                }
                'dll' {
                    [void](Remove-InstalledDll -InstallDir $step.InstallDir -DllName $step.DllName -Existed ([string]$step.Existed) -Sddl ([string]$step.Sddl))
                }
                'mode' {
                    [void](Remove-Value -Path $step.Path -Name $step.Name)
                }
                'acl' {
                    Restore-AclRecord -Path $step.Path -Sddl ([string]$step.Sddl) -Children $step.Children
                    $hasChildren = $false
                    if ($step -is [System.Collections.IDictionary]) { $hasChildren = $step.ContainsKey('Children') }
                    if (-not $hasChildren) {
                        Write-Host 'rollback: no child ACL record in this journal (older backup); the folder was restored, its children were not recorded'
                    }
                }
            }
        } catch {
            Write-Host ('rollback step failed: ' + $_.Exception.Message)
        }
    }
    # The journal records whether the key was there before Apply: deleting a key the install did
    # not create would throw away another install record (offline review 2026-12-04).
    $keyCreated = $true
    for ($index = 0; $index -lt $Journal.Count; $index++) {
        $entry = $Journal[$index]
        if ([string]$entry.Kind -eq 'productkey') { $keyCreated = ([string]$entry.Value -eq 'absent') }
    }
    if ($keyCreated) {
        $keyState = Remove-ProductKey -Path $ProductKey
    } else {
        $keyState = 'kept (it existed before the install)'
    }
    Write-Host ('rollback: install record key ' + $keyState)
}

function ConvertFrom-RegData {
    param([string]$Data)
    if ([string]::IsNullOrWhiteSpace($Data)) { return '' }
    $text = ([string]$Data).Trim()
    if ($text -match '^hex\(7\):(.*)$') {
        $hex = ($matches[1]) -replace '\\', ''
        $parts = $hex -split ','
        $bytes = New-Object System.Collections.Generic.List[byte]
        foreach ($part in $parts) {
            $value = $part.Trim()
            if ($value.Length -eq 0) { continue }
            [void]$bytes.Add([System.Convert]::ToByte($value, 16))
        }
        $raw = [System.Text.Encoding]::Unicode.GetString($bytes.ToArray())
        $items = $raw.Split([char]0)
        $result = New-Object System.Collections.ArrayList
        foreach ($item in $items) {
            if ($item.Length -gt 0) { [void]$result.Add($item) }
        }
        return @($result.ToArray())
    }
    if ($text -match '^"(.*)"$') { return ($matches[1] -replace '\\\\', '\') }
    return $text
}

function Read-RegExport {
    param([string]$Path)
    if (-not (Test-Path -LiteralPath $Path)) { throw ('registry export not found: ' + $Path) }
    $text = [System.IO.File]::ReadAllText($Path, [System.Text.Encoding]::Unicode)
    $lines = $text -split '\r?\n'
    $joined = New-Object System.Collections.ArrayList
    $pending = ''
    foreach ($line in $lines) {
        $current = [string]$line
        if ($pending.Length -gt 0) {
            $current = $pending + $current
            $pending = ''
        }
        if ($current.EndsWith('\')) {
            $pending = $current.Substring(0, $current.Length - 1)
            continue
        }
        [void]$joined.Add($current)
    }
    if ($pending.Length -gt 0) { [void]$joined.Add($pending) }

    $values = @{}
    $inSection = $false
    foreach ($line in $joined) {
        $trimmed = ([string]$line).Trim()
        if ($trimmed.Length -eq 0) { continue }
        if ($trimmed.StartsWith(';')) { continue }
        if ($trimmed.StartsWith('[')) {
            $inSection = ($trimmed -match '\\FxProperties\]$')
            continue
        }
        if (-not $inSection) { continue }
        $name = $null
        $data = $null
        if ($trimmed -match '^"([^"]*)"=(.*)$') {
            $name = $matches[1]
            $data = $matches[2]
        } elseif ($trimmed -match '^@=(.*)$') {
            $name = ''
            $data = $matches[1]
        } else {
            continue
        }
        $values[$name] = ConvertFrom-RegData -Data $data
    }
    return $values
}

function Read-RegBackup {
    param([string]$Path)
    $raw = Read-RegExport -Path $Path
    $result = @{}
    foreach ($name in $SlotIndex.Keys) {
        $valueName = Get-SlotValueName -SlotName $name
        if ($raw.ContainsKey($valueName)) { $result[$name] = @($raw[$valueName]) }
    }
    return $result
}

function Read-RegBackupKind {
    param([string]$Path)
    $kinds = @{}
    foreach ($slotName in $SlotIndex.Keys) { $kinds[$slotName] = 'MultiString' }
    if (-not (Test-Path -LiteralPath $Path)) { return $kinds }
    $text = [System.IO.File]::ReadAllText($Path, [System.Text.Encoding]::Unicode)
    $lines = $text -split '\r?\n'
    $joined = New-Object System.Collections.ArrayList
    $pending = ''
    foreach ($line in $lines) {
        $current = [string]$line
        if ($pending.Length -gt 0) {
            $current = $pending + $current
            $pending = ''
        }
        if ($current.EndsWith('\')) {
            $pending = $current.Substring(0, $current.Length - 1)
            continue
        }
        [void]$joined.Add($current)
    }
    if ($pending.Length -gt 0) { [void]$joined.Add($pending) }
    foreach ($slotName in $SlotIndex.Keys) {
        $prefix = '"' + (Get-SlotValueName -SlotName $slotName) + '"='
        foreach ($line in $joined) {
            $trimmed = ([string]$line).Trim()
            if (-not $trimmed.StartsWith($prefix)) { continue }
            $data = $trimmed.Substring($prefix.Length)
            if ($data -match '^hex\(7\):') { $kinds[$slotName] = 'MultiString' } else { $kinds[$slotName] = 'String' }
            break
        }
    }
    return $kinds
}

function Invoke-Probe {
    param([string]$ClsidArg = '')
    Write-Host 'LibreSpatial installer: probe'
    Write-Host ('program data: ' + $ProgramDataRoot)
    $endpoints = @()
    $problems = ''
    try { $endpoints = @(Get-Endpoints) } catch { $problems = $_.Exception.Message }
    if ($endpoints.Count -eq 0) {
        Write-Host 'endpoints: none readable on this host'
        if ($problems.Length -gt 0) { Write-Host ('endpoint enumeration: ' + $problems) }
    } else {
        Write-Host ('endpoints: ' + $endpoints.Count + ' render')
        foreach ($endpoint in $endpoints) {
            $parts = New-Object System.Collections.ArrayList
            if ([string]::IsNullOrWhiteSpace($endpoint.FxKey)) {
                [void]$parts.Add('no FxProperties key')
            } else {
                foreach ($name in $SlotOrder) {
                    $values = Get-SlotValues -FxKey $endpoint.FxKey -SlotName $name
                    if ($null -eq $values) {
                        [void]$parts.Add($name + '=empty')
                    } else {
                        [void]$parts.Add($name + '=' + (@($values) -join ','))
                    }
                }
            }
            $flag = ''
            if ($endpoint.Default) { $flag = ' [default]' }
            $label = $endpoint.Guid
            if ([string]::IsNullOrWhiteSpace($label)) { $label = $endpoint.Id }
            Write-Host ('  ' + $label + $flag + ' ' + $endpoint.Name + ' :: ' + ($parts -join ' '))
        }
    }
    $ladder = ''
    $choice = Resolve-TargetEndpoint -EndpointGuidArg '' -EnvironmentValue $env:TARGET_ENDPOINT -Endpoints $endpoints
    if ($null -ne $choice.Endpoint) {
        $slots = [ordered]@{}
        foreach ($name in $SlotOrder) { $slots[$name] = Get-SlotValues -FxKey $choice.Endpoint.FxKey -SlotName $name }
        $ladder = Get-LadderSlot -SlotValues $slots
        if ([string]::IsNullOrWhiteSpace($ladder)) { $ladder = 'none' }
        Write-Host ('target: ' + $choice.Source + ' ' + $choice.Endpoint.Guid + ' ladder slot ' + $ladder)
    } else {
        Write-Host 'target: none (no default render endpoint)'
    }
    $guard = Get-GuardValue
    if ($guard -eq $GuardAbsent) {
        Write-Host 'signature check: ACTIVE (an unsigned APO will not load on this machine)'
    } else {
        Write-Host ('signature check: DISABLED (DisableProtectedAudioDG=' + $guard + ')')
    }
    if (Test-Path -LiteralPath $ConfigPath) {
        Write-Host ('config: present ' + $ConfigPath)
    } else {
        Write-Host ('config: missing (Apply would create it once): ' + $ConfigPath)
    }
    if (Test-Path -LiteralPath $ProductKey) {
        $records = Get-OriginalRecords
        Write-Host ('install record: present, ' + $records.Count + ' device(s)')
    } else {
        Write-Host 'install record: absent'
    }
    if (Test-Admin) { Write-Host 'administrator: True' } else { Write-Host 'administrator: False' }
    Write-Host 'mode: dry run (no writes)'
}

function Invoke-Verify {
    param([string]$ClsidArg = '')
    $problems = New-Object System.Collections.ArrayList
    $records = Get-OriginalRecords
    if ($records.Count -eq 0) { [void]$problems.Add('no install record under ' + $ProductKeyName) }
    foreach ($key in @($records.Keys)) {
        $parsed = Read-OriginalRecord -Text $records[$key]
        if ([string]::IsNullOrWhiteSpace($parsed.fxKey)) {
            [void]$problems.Add('record for ' + $key + ' has no FxProperties path')
            continue
        }
        $values = @(Get-SlotValues -FxKey $parsed.fxKey -SlotName $parsed.slot)
        $found = $false
        foreach ($value in $values) {
            if (([string]$value).Trim() -ieq $ClsidArg) { $found = $true }
        }
        if (-not $found) { [void]$problems.Add('slot ' + $parsed.slot + ' of ' + $key + ' does not hold our CLSID') }
        # A Repoint registers the DLL where the record now points, which is not the install
        # directory; verify must look there first or every repoint fails its own check (review I5).
        $dllPath = Join-Path -Path $ApoDir -ChildPath $parsed.dll
        $recordedPath = [string](Get-RegValue -Path $ProductKey -Name $DllPathValue)
        if ((-not [string]::IsNullOrWhiteSpace($recordedPath)) -and ([System.IO.Path]::GetFileName($recordedPath) -ieq $parsed.dll)) {
            $dllPath = $recordedPath
        }
        if (-not (Test-Path -LiteralPath $dllPath)) {
            [void]$problems.Add('registered DLL is missing: ' + $dllPath)
        } else {
            # Existence is not enough: audiodg opens the module as LOCAL SERVICE and skips one it
            # may not read (rows 444-446). Without this the MSI verify passed on a folder a failed
            # apply had narrowed to SYSTEM and Administrators (D-ACL-1's neighbour).
            $serviceRead = Get-ServiceFolderRead -Path $dllPath
            if (-not $serviceRead.Ok) {
                [void]$problems.Add('local service cannot read ' + $dllPath + ' (ACL: ' + $serviceRead.Reason + ')')
            }
        }
    }
    if ($problems.Count -gt 0) { throw ('verify failed: ' + (@($problems) -join '; ')) }
    Write-Host 'verify: ok'
}

function Invoke-Apply {
    param(
        [string]$EndpointGuidArg = '',
        [string]$SlotArg = '',
        [string]$ClsidArg = '',
        [string]$DllPathArg = '',
        [string]$BackupRootArg = '',
        [switch]$AllowUnsignedArg,
        [switch]$NoRestartArg,
        [switch]$ApplyArg,
        [string]$ConsentArg = '',
        [bool]$IsAdminArg = $false
    )
    $gate = Get-ApplyGate -Unsigned:$AllowUnsignedArg -Consent $ConsentArg -IsAdmin $IsAdminArg
    if ($gate -eq $ExitDeclined) {
        Write-Host 'installer: unsigned install declined; nothing was changed (exit 1602)'
        return $gate
    }
    if ($gate -eq $ExitElevationRefused) {
        Write-Host 'installer: elevation refused; nothing was changed (exit 1223)'
        return $gate
    }

    $endpoints = @()
    try { $endpoints = @(Get-Endpoints) } catch { $endpoints = @() }
    $choice = Resolve-TargetEndpoint -EndpointGuidArg $EndpointGuidArg -EnvironmentValue $env:TARGET_ENDPOINT -Endpoints $endpoints
    if ($null -eq $choice.Endpoint) {
        Write-Host ('installer: target endpoint not found: ' + $choice.Wanted + ' (from ' + $choice.Source + '); nothing was changed')
        return $ExitFailure
    }
    $target = $choice.Endpoint
    $deviceKey = Get-DeviceKey -Id $target.Guid
    if ([string]::IsNullOrWhiteSpace($deviceKey)) {
        Write-Host 'installer: the target endpoint has no endpoint GUID; nothing was changed'
        return $ExitFailure
    }
    $fxKey = [string]$target.FxKey
    if ([string]::IsNullOrWhiteSpace($fxKey)) {
        Write-Host ('installer: the target endpoint has no FxProperties key: ' + $deviceKey + '; nothing was changed')
        return $ExitFailure
    }

    $slots = [ordered]@{}
    foreach ($name in $SlotOrder) { $slots[$name] = Get-SlotValues -FxKey $fxKey -SlotName $name }

    $chosen = ''
    if (-not [string]::IsNullOrWhiteSpace($SlotArg)) {
        $chosen = $SlotArg.Trim().ToUpperInvariant()
        if (-not $SlotIndex.ContainsKey($chosen)) {
            Write-Host ('installer: unknown slot ' + $SlotArg + '; nothing was changed')
            return $ExitFailure
        }
    } else {
        $chosen = Get-LadderSlot -SlotValues $slots
    }

    $pre = Test-InstallPrecondition -SlotValues $slots -ClsidArg $ClsidArg -LadderSlot $chosen
    if (-not $pre.Ok) {
        Write-Host ('installer: refused before any change: ' + $pre.Reason)
        return $ExitFailure
    }

    $current = Get-Prop -InputObject $slots -Name $chosen
    $displaced = ''
    if ($null -ne $current) { $displaced = [string](@($current)[0]) }
    if ($null -eq $current) {
        Write-Host ('installer: refused before any change: slot ' + $chosen + ' holds no effect')
        return $ExitFailure
    }
    $modeName = Get-ModeSetValueName -SlotName $chosen
    $modePresent = Get-ModeSetPresent -FxKey $fxKey -SlotName $chosen

    $backupRoot = $BackupRootArg
    if ([string]::IsNullOrWhiteSpace($backupRoot)) { $backupRoot = $BackupRootDefault }

    if (-not $ApplyArg) {
        Write-Host ('mode: dry run (no writes) - would use slot ' + $chosen + ' of ' + $deviceKey + ', displacing ' + $displaced + ', backup under ' + $backupRoot)
        return 0
    }

    $journal = New-Object System.Collections.ArrayList
    # Measured before the first write: rollback may only delete the product key when the install
    # created it, and the backup has to carry the same fact for Restore.
    $productKeyExisted = Test-Path -LiteralPath $ProductKey
    $backupPath = ''
    $dllName = ''
    try {
        # Recorded before the first write, and at the product root rather than at the apo folder:
        # Initialize-ProductFolders narrows the root, the backup folder and the apo folder, so a
        # record taken afterwards puts the installer's own ACLs back instead of the ones the
        # machine had (rows 495, 506: D:AI came back as D:P). A record of the apo folder alone
        # cannot be restored byte-exact after its parent was narrowed, because the inherited
        # entries come from the parent and the parent therefore has to be put back first.
        $productRecord = Get-AclRecord -Path $ProgramDataRoot
        [void]$journal.Add(@{ Kind = 'acl'; Path = $ProgramDataRoot; Sddl = [string]$productRecord.Sddl; Children = @($productRecord.Children) })
        # The product folders are created and narrowed before the first write: the backup, the
        # installed DLL and the records must not sit under an ACL a standard user inherits
        # (review I3).
        Initialize-ProductFolders -Root $ProgramDataRoot -Backup $backupRoot -Apo $ApoDir
        $backupPath = Save-Backup -Root $backupRoot -DeviceKey $deviceKey -FxKey $fxKey -SlotName $chosen -SlotValues $slots -ModePresent $modePresent -ProductKeyPresent $productKeyExisted
        [void]$journal.Add(@{ Kind = 'productkey'; Value = ($(if ($productKeyExisted) { 'present' } else { 'absent' })) })

        $valueName = Get-SlotValueName -SlotName $chosen
        $originalValues = @()
        if ($null -ne $current) { $originalValues = @($current) }
        $originalKind = Get-SlotValueKind -FxKey $fxKey -Name $valueName
        [void]$journal.Add(@{ Kind = 'slot'; Path = $fxKey; Name = $valueName; Values = $originalValues; ValueKind = $originalKind })

        # audiodg runs as LOCAL SERVICE and has to read the DLL it hosts. The record taken before
        # the first write goes into the backup folder too, so restore puts back the ACL the
        # machine had, children included.
        [System.IO.File]::WriteAllText((Join-Path -Path $backupPath -ChildPath 'apo-acl.sddl'), [string]$productRecord.Sddl, (New-Object System.Text.UTF8Encoding($false)))
        $childrenJson = @{ path = $ProgramDataRoot; children = @($productRecord.Children) } | ConvertTo-Json -Depth 5
        [System.IO.File]::WriteAllText((Join-Path -Path $backupPath -ChildPath 'apo-acl-children.json'), $childrenJson, (New-Object System.Text.UTF8Encoding($false)))
        Grant-ServiceFolderRead -Path $ApoDir

        $dllTarget = Join-Path -Path $ApoDir -ChildPath (Get-InstalledDllName -Source $DllPathArg)
        $dllExisted = [string][System.IO.File]::Exists($dllTarget)
        $dllSddlBefore = ''
        if ($dllExisted -eq 'True') { $dllSddlBefore = Get-PathAclSddl -Path $dllTarget }
        $dllName = Register-ApoDll -Source $DllPathArg -InstallDir $ApoDir
        [void]$journal.Add(@{ Kind = 'dll'; InstallDir = $ApoDir; DllName = $dllName; Existed = $dllExisted; Sddl = $dllSddlBefore })

        Write-SlotValue -FxKey $fxKey -Name $valueName -Clsid $ClsidArg
        if (-not $modePresent) {
            Set-MultiString -Path $fxKey -Name $modeName -Values @($ModeSetValue)
            [void]$journal.Add(@{ Kind = 'mode'; Path = $fxKey; Name = $modeName })
        }

        # Nothing else creates the product key (the MSI only reads it through RegistrySearch), so
        # on a machine that never held a record the first write would fail to open the key.
        # The registry API, not the provider: New-Item under HKLM\SOFTWARE is refused on a real
        # machine even elevated, and CreateSubKey opens the key when it already exists.
        if (-not (Test-Path -LiteralPath $ProductKey)) {
            $created = [Microsoft.Win32.Registry]::LocalMachine.CreateSubKey($ProductSubKey)
            if ($null -eq $created) { throw ('cannot create ' + $ProductKeyName) }
            $created.Close()
        }
        Set-StringValue -Path $ProductKey -Name ($RecordPrefix + '\' + $deviceKey) -Value (Format-OriginalRecord -SlotName $chosen -Displaced $displaced -BackupPath $backupPath -DllName $dllName -FxKey $fxKey)
        [void]$journal.Add(@{ Kind = 'value'; Path = $ProductKey; Name = ($RecordPrefix + '\' + $deviceKey); Value = '' })
        Set-StringValue -Path $ProductKey -Name $DllNameValue -Value $dllName
        [void]$journal.Add(@{ Kind = 'value'; Path = $ProductKey; Name = $DllNameValue; Value = '' })
        Set-StringValue -Path $ProductKey -Name $DllPathValue -Value (Join-Path -Path $ApoDir -ChildPath $dllName)
        [void]$journal.Add(@{ Kind = 'value'; Path = $ProductKey; Name = $DllPathValue; Value = '' })
        Write-EndpointValue -Path $ProductKey -Name $EndpointValue -Value ([string]$target.Guid) -Journal $journal

        if ($AllowUnsignedArg) {
            $previous = Save-GuardRecord -CurrentValue (Get-GuardValue)
            [void]$journal.Add(@{ Kind = 'value'; Path = $ProductKey; Name = $GuardValue; Value = '' })
            # The audio key holds a DWORD, so rollback has to put a DWORD back (or delete the
            # value) rather than write the record as a string (review F-WP10-3).
            [void]$journal.Add(@{ Kind = 'guard'; Path = $GuardKey; Name = $GuardValue; Value = $previous })
            [void](Restore-Guard -Recorded $previous)
            Set-DwordValue -Path $GuardKey -Name $GuardValue -Value 1
            Set-StringValue -Path $ProductKey -Name $ConsentValue -Value ((Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ'))
            [void]$journal.Add(@{ Kind = 'value'; Path = $ProductKey; Name = $ConsentValue; Value = '' })
        }

        Assert-NoReparsePoint -Path $ConfigDir
        [void][System.IO.Directory]::CreateDirectory($ConfigDir)
        Set-FolderAcl -Path $ConfigDir -Spec (Get-ConfigAclSpec)
        [void][System.IO.Directory]::CreateDirectory($LogDir)
        Set-FolderAcl -Path $LogDir -Spec (Get-LogsAclSpec)
        $configState = Write-ConfigFile -Path $ConfigPath
        Write-Host ('install: ok - ' + $deviceKey + ' slot ' + $chosen + ' -> ' + $dllName + ' (backup ' + $backupPath + ', config ' + $configState + ')')
        return 0
    } catch {
        Undo-Journal -Journal $journal
        Write-Host ('installer: install failed: ' + $_.Exception.Message + ' (all changes rolled back)')
        return $ExitFailure
    } finally {
        if ($journal.Count -gt 0) { Restart-AudioService -NoRestart:$NoRestartArg }
    }
}

function Invoke-Repoint {
    param(
        [string]$EndpointGuidArg = '',
        [string]$DllPathArg = '',
        [string]$ClsidArg = '',
        [switch]$AllowUnsignedArg,
        [switch]$NoRestartArg,
        [switch]$ApplyArg,
        [string]$ConsentArg = '',
        [bool]$IsAdminArg = $false
    )
    $gate = Get-ApplyGate -Unsigned:$AllowUnsignedArg -Consent $ConsentArg -IsAdmin $IsAdminArg
    if ($gate -eq $ExitDeclined) {
        Write-Host 'installer: unsigned install declined; nothing was changed (exit 1602)'
        return $gate
    }
    if ($gate -eq $ExitElevationRefused) {
        Write-Host 'installer: elevation refused; nothing was changed (exit 1223)'
        return $gate
    }

    $records = Get-OriginalRecords
    $choice = Resolve-RepointRecord -EndpointGuidArg $EndpointGuidArg -EnvironmentValue $env:TARGET_ENDPOINT -Records $records
    if (-not $choice.Ok) {
        Write-Host ('installer: refused before any change: ' + $choice.Reason)
        return $ExitFailure
    }
    $parsed = Read-OriginalRecord -Text $choice.Record
    if ([string]::IsNullOrWhiteSpace($parsed.fxKey)) {
        Write-Host ('installer: refused before any change: the record for ' + $choice.DeviceKey + ' has no FxProperties path')
        return $ExitFailure
    }
    $holders = 0
    foreach ($value in @(Get-SlotValues -FxKey $parsed.fxKey -SlotName $parsed.slot)) {
        if (([string]$value).Trim() -ieq $ClsidArg) { $holders = $holders + 1 }
    }
    if ($holders -eq 0) {
        Write-Host ('installer: refused before any change: slot ' + $parsed.slot + ' of ' + $choice.DeviceKey + ' does not hold our CLSID; run Repair')
        return $ExitFailure
    }
    $dllName = ''
    if (-not [string]::IsNullOrWhiteSpace($DllPathArg)) {
        try { $dllName = [System.IO.Path]::GetFileName(([string]$DllPathArg).Trim('"')) } catch { $dllName = '' }
    }
    if ([string]::IsNullOrWhiteSpace($dllName)) {
        Write-Host 'installer: refused before any change: no DLL path given (-DllPath)'
        return $ExitFailure
    }
    $target = [string]$DllPathArg
    if (-not [System.IO.File]::Exists($target)) {
        Write-Host ('installer: refused before any change: the new DLL is not in the install directory: ' + $target)
        return $ExitFailure
    }

    if (-not $ApplyArg) {
        Write-Host ('mode: dry run (no writes) - would register ' + $dllName + ' and point ' + $choice.DeviceKey + ' slot ' + $parsed.slot + ' at it')
        return 0
    }

    $priorDllName = Get-RegValue -Path $ProductKey -Name $DllNameValue
    $priorDllPath = Get-RegValue -Path $ProductKey -Name $DllPathValue
    $priorRecord = [string]$choice.Record
    $recordName = $RecordPrefix + '\' + $choice.DeviceKey
    $wrote = $false
    $failure = $null
    try {
        [void](Register-InstalledDll -Path $target)
        $wrote = $true
        Write-Host ('repoint: registered ' + $dllName)
        Set-StringValue -Path $ProductKey -Name $DllNameValue -Value $dllName
        Write-Host ('repoint: ' + $DllNameValue + ' -> ' + $dllName)
        Set-StringValue -Path $ProductKey -Name $DllPathValue -Value $target
        Write-Host ('repoint: ' + $DllPathValue + ' -> ' + $target)
        $recordText = Format-OriginalRecord -SlotName $parsed.slot -Displaced $parsed.displaced -BackupPath $parsed.backup -DllName $dllName -FxKey $parsed.fxKey
        Set-StringValue -Path $ProductKey -Name $recordName -Value $recordText
        Write-Host ('repoint: ' + $recordName + ' -> ' + $dllName)
    } catch {
        $failure = $_
    }
    if ($wrote) { Restart-AudioService -NoRestart:$NoRestartArg }
    if ($null -eq $failure) {
        try {
            Invoke-Verify -ClsidArg $ClsidArg
        } catch {
            $failure = $_
        }
    }
    if ($null -ne $failure) {
        $undoProblems = New-Object System.Collections.ArrayList
        if ($wrote) {
            # A repoint that fails after writing must leave the install as it was (review I6):
            # put back the previous values and record, and drop the new registration.
            try {
                if ($null -ne $priorDllName) { Set-StringValue -Path $ProductKey -Name $DllNameValue -Value ([string]$priorDllName) } else { [void](Remove-Value -Path $ProductKey -Name $DllNameValue) }
                if ($null -ne $priorDllPath) { Set-StringValue -Path $ProductKey -Name $DllPathValue -Value ([string]$priorDllPath) } else { [void](Remove-Value -Path $ProductKey -Name $DllPathValue) }
                Set-StringValue -Path $ProductKey -Name $recordName -Value $priorRecord
            } catch { [void]$undoProblems.Add($_.Exception.Message) }
            try { [void](Unregister-ApoDll -InstallDir (Split-Path -Path $target -Parent) -DllName $dllName) } catch { [void]$undoProblems.Add($_.Exception.Message) }
        }
        if ($undoProblems.Count -eq 0) {
            Write-Host ('installer: repoint failed: ' + $failure.Exception.Message + ' (the change was undone)')
        } else {
            Write-Host ('installer: repoint failed: ' + $failure.Exception.Message + ' (undo incomplete: ' + (@($undoProblems) -join '; ') + '; run Repair)')
        }
        return $ExitFailure
    }
    Write-Host ('repoint: ok - ' + $choice.DeviceKey + ' slot ' + $parsed.slot + ' -> ' + $dllName)
    return 0
}

function Invoke-RestoreOne {
    param([string]$DeviceKey, [string]$Record)
    $parsed = Read-OriginalRecord -Text $Record
    if ([string]::IsNullOrWhiteSpace($parsed.backup)) { throw ('no backup path recorded for device ' + $DeviceKey) }
    if (-not (Test-Path -LiteralPath $parsed.backup)) { throw ('recorded backup folder is missing: ' + $parsed.backup) }
    # Restoring the slot without restoring the audio guard would leave the signature check off
    # after a rollback that had turned it off (review I4).
    [void](Restore-GuardFromRecord)
    $regFile = Join-Path -Path $parsed.backup -ChildPath 'FxProperties.reg'
    $stateFile = Join-Path -Path $parsed.backup -ChildPath 'state.json'
    if (Test-Path -LiteralPath $regFile) {
        # reg.exe import asks for KEY_ALL_ACCESS, which FxProperties refuses even to an
        # administrator (docs/PLATFORM.md:55). Restore therefore writes the recorded values
        # through the same rights-limited open the installer uses, and keeps the value type
        # the export recorded so the result is byte-identical to the backup.
        $backupValues = Read-RegBackup -Path $regFile
        $backupKinds = Read-RegBackupKind -Path $regFile
        foreach ($slotName in $SlotOrder) {
            if (-not $backupValues.ContainsKey($slotName)) {
                # Absent in the export means absent before the install: remove what Apply added.
                Restore-SlotValue -FxKey $parsed.fxKey -Name (Get-SlotValueName -SlotName $slotName) -Values @() -ValueKind 'Absent'
                continue
            }
            $slotKind = 'MultiString'
            if ($backupKinds.ContainsKey($slotName)) { $slotKind = [string]$backupKinds[$slotName] }
            Restore-SlotValue -FxKey $parsed.fxKey -Name (Get-SlotValueName -SlotName $slotName) -Values @($backupValues[$slotName]) -ValueKind $slotKind
        }
    } elseif (Test-Path -LiteralPath $stateFile) {
        $state = Get-Content -LiteralPath $stateFile -Raw | ConvertFrom-Json
        $fxKey = [string]$parsed.fxKey
        if ([string]::IsNullOrWhiteSpace($fxKey)) { $fxKey = [string]$state.fxKey }
        foreach ($name in $SlotOrder) {
            $values = Get-Prop -InputObject $state.values -Name $name
            if ($null -ne $values) { Set-MultiString -Path $fxKey -Name (Get-SlotValueName -SlotName $name) -Values @($values) }
        }
    } else {
        throw ('backup folder holds neither FxProperties.reg nor state.json: ' + $parsed.backup)
    }
    if (Test-Path -LiteralPath $stateFile) {
        $modeState = Get-Content -LiteralPath $stateFile -Raw | ConvertFrom-Json
        $modeAdded = $null -ne $modeState.PSObject.Properties['modePresent']
        if ($modeAdded -and -not [bool]$modeState.modePresent) {
            $modeFxKey = [string]$parsed.fxKey
            if ([string]::IsNullOrWhiteSpace($modeFxKey)) { $modeFxKey = [string]$modeState.fxKey }
            if (-not [string]::IsNullOrWhiteSpace($modeFxKey)) {
                [void](Remove-Value -Path $modeFxKey -Name (Get-ModeSetValueName -SlotName ([string]$parsed.slot)))
            }
        }
    }
    # A restore must finish even when the registration is already gone (an earlier unregister,
    # or a hand cleanup); regsvr32 /u then exits non-zero and there is nothing left to remove.
    try {
        [void](Unregister-ApoDll -InstallDir $ApoDir -DllName $parsed.dll)
    } catch {
        # Only a registration that is really gone may pass; a locked or failing DLL must not.
        if (Test-Path -LiteralPath ('Registry::HKEY_CLASSES_ROOT\CLSID\' + $Clsid)) { throw }
        Write-Host ('restore: registration already gone for ' + $parsed.dll + ' (' + $_.Exception.Message + ')')
    }
    # Apply added LOCAL SERVICE read on the apo folder; the record taken before the first write
    # puts the folder and every child back exactly as they were (offline review 2026-12-04).
    $apoAclFile = Join-Path -Path $parsed.backup -ChildPath 'apo-acl.sddl'
    if (Test-Path -LiteralPath $apoAclFile) {
        $savedApoAcl = [System.IO.File]::ReadAllText($apoAclFile)
        $savedChildren = $null
        $savedAclPath = $ApoDir
        $childrenFile = Join-Path -Path $parsed.backup -ChildPath 'apo-acl-children.json'
        if (Test-Path -LiteralPath $childrenFile) {
            $savedRecord = Get-Content -LiteralPath $childrenFile -Raw | ConvertFrom-Json
            $savedChildren = $savedRecord.children
            # Backups taken before 2026-12-05 carry no path: their record is the apo folder.
            if ($savedRecord.PSObject.Properties['path']) {
                if (-not [string]::IsNullOrWhiteSpace([string]$savedRecord.path)) { $savedAclPath = [string]$savedRecord.path }
            }
        } else {
            Write-Host 'restore: this backup has no child ACL record (older backup); the folder was restored, its children were not recorded'
        }
        Restore-AclRecord -Path $savedAclPath -Sddl $savedApoAcl -Children $savedChildren
        Write-Host ('restore: apo folder ACL put back (' + $savedAclPath + ')')
    }
    return ('restored ' + $DeviceKey + ' from ' + $parsed.backup)
}

function Invoke-RestoreAll {
    param([string]$ClsidArg = '', [switch]$NoRestartArg)
    $records = Get-OriginalRecords
    if ($records.Count -eq 0) {
        Write-Host 'restore: no recorded device; nothing to do'
        return 0
    }
    $failed = 0
    foreach ($key in @($records.Keys)) {
        try {
            $line = Invoke-RestoreOne -DeviceKey $key -Record $records[$key]
            Write-Host ('restore: ' + $line)
        } catch {
            $failed = $failed + 1
            Write-Host ('installer: restore failed for ' + $key + ': ' + $_.Exception.Message)
        }
    }
    if ($failed -eq 0) {
        # Restore deletes the product key only when every restored backup shows the install created
        # it; a key that was already there belongs to an earlier install (offline review 2026-12-04).
        $createdByInstall = $true
        foreach ($key in @($records.Keys)) {
            $parsed = Read-OriginalRecord -Text $records[$key]
            $stateFile = Join-Path -Path $parsed.backup -ChildPath 'state.json'
            $present = $true
            if (Test-Path -LiteralPath $stateFile) {
                $state = Get-Content -LiteralPath $stateFile -Raw | ConvertFrom-Json
                if ($null -ne $state.PSObject.Properties['productKeyPresent']) { $present = [bool]$state.productKeyPresent }
            }
            if ($present) { $createdByInstall = $false }
        }
        if ($createdByInstall) {
            Write-Host ('restore: install record key ' + (Remove-ProductKey -Path $ProductKey) + ' (the install created it)')
        } else {
            Write-Host 'restore: install record key kept (it existed before the install)'
        }
    }
    Restart-AudioService -NoRestart:$NoRestartArg
    if ($failed -gt 0) { return $ExitFailure }
    return 0
}

function Invoke-Unregister {
    param([string]$ClsidArg = '', [switch]$ApplyArg, [switch]$NoRestartArg)
    if (-not $ApplyArg) {
        Write-Host 'mode: dry run (no writes) - unregister would remove the effect and its install record'
        return 0
    }
    $clsidValue = $ClsidArg
    $body = {
        $records = Get-OriginalRecords
        foreach ($key in @($records.Keys)) {
            $parsed = Read-OriginalRecord -Text $records[$key]
            if ([string]::IsNullOrWhiteSpace($parsed.dll)) { continue }
            [void](Unregister-ApoDll -InstallDir $ApoDir -DllName $parsed.dll)
        }
        $attribution = Remove-AttributedClsid -ClsidArg $clsidValue
        Write-Host ('unregister: CLSID registry entries ' + $attribution)
        [void](Restore-GuardFromRecord)
        foreach ($key in @($records.Keys)) {
            [void](Remove-Value -Path $ProductKey -Name ($RecordPrefix + '\' + $key))
        }
        [void](Remove-Value -Path $ProductKey -Name $DllNameValue)
        [void](Remove-Value -Path $ProductKey -Name $DllPathValue)
        [void](Remove-Value -Path $ProductKey -Name $ConsentValue)
        [void](Remove-Value -Path $ProductKey -Name $GuardValue)
        Write-Host 'unregister: install record removed'
        $keyState = Remove-ProductKey -Path $ProductKey
        if ($keyState -eq 'denied') {
            Write-Host ('unregister: warning - could not delete ' + $ProductKeyName + ' (access denied); remove it by hand if it stays')
        } else {
            Write-Host ('unregister: install record key ' + $keyState)
        }
    }.GetNewClosure()
    try {
        Invoke-WithRestart -Body $body -NoRestart:$NoRestartArg
    } catch {
        Write-Host ('installer: unregister failed: ' + $_.Exception.Message)
        return $ExitFailure
    }
    return 0
}

$scriptExitCode = 0
Repair-DesktopModulePath
$consentValue = Get-ConsentValue -EnvironmentValue $env:ACCEPT_UNSIGNED
$isAdmin = Test-Admin
try {
    switch ($Action) {
        'Probe' {
            Invoke-Probe -ClsidArg $Clsid
            $scriptExitCode = 0
        }
        'Apply' {
            $scriptExitCode = Invoke-Apply -EndpointGuidArg $EndpointGuid -SlotArg $Slot -ClsidArg $Clsid -DllPathArg $DllPath -BackupRootArg $BackupDir -AllowUnsignedArg:$AllowUnsigned -NoRestartArg:$NoRestart -ApplyArg:$Apply -ConsentArg $consentValue -IsAdminArg $isAdmin
        }
        'Verify' {
            Invoke-Verify -ClsidArg $Clsid
            $scriptExitCode = 0
        }
        'Restore' {
            $scriptExitCode = Invoke-RestoreAll -ClsidArg $Clsid -NoRestartArg:$NoRestart
        }
        'Unregister' {
            $scriptExitCode = Invoke-Unregister -ClsidArg $Clsid -ApplyArg:$Apply -NoRestartArg:$NoRestart
        }
        'Repoint' {
            $scriptExitCode = Invoke-Repoint -EndpointGuidArg $EndpointGuid -DllPathArg $DllPath -ClsidArg $Clsid -AllowUnsignedArg:$AllowUnsigned -NoRestartArg:$NoRestart -ApplyArg:$Apply -ConsentArg $consentValue -IsAdminArg $isAdmin
        }
    }
} catch {
    Write-Host ('installer: ' + $_.Exception.Message)
    $scriptExitCode = $ExitFailure
}
exit $scriptExitCode
