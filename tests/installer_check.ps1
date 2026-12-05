# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 the LibreSpatial contributors

#Requires -Version 5.1
<#
.SYNOPSIS
    Offline checks for installer/Install.ps1.

.DESCRIPTION
    Parses the installer, redefines its functions in this session and exercises
    them against synthetic data. Registry writes go to throwaway HKCU keys that
    are deleted again; nothing is written to HKLM, nothing is elevated and the
    audio service is never restarted: the restart is mocked.
#>
[CmdletBinding()]
param(
    [string]$Script = ''
)

$ErrorActionPreference = 'Stop'

if ([string]::IsNullOrWhiteSpace($Script)) {
    $Script = Join-Path -Path (Split-Path -Path $PSScriptRoot -Parent) -ChildPath 'installer\Install.ps1'
}

$script:Checks = 0
$script:Failures = 0

function Expect {
    param([string]$Name, $Actual, $Expected)
    $script:Checks = $script:Checks + 1
    if ("$Actual" -ceq "$Expected") { return }
    $script:Failures = $script:Failures + 1
    Write-Host ('FAIL ' + $Name)
    Write-Host ('  actual  : ' + "$Actual")
    Write-Host ('  expected: ' + "$Expected")
}

function Wrap-At {
    param([string]$Text, [int]$Index)
    if ($Text.Length -le ($Index + 2)) { return $Text }
    $head = $Text.Substring(0, $Index)
    $tail = $Text.Substring($Index)
    $break = [string][char]13 + [string][char]10
    if ($head.EndsWith(',')) { return ($head + '\' + $break + $tail) }
    return ($head + ',\' + $break + $tail)
}

function New-Hex7Line {
    param([string]$Name, [string[]]$Values)
    $bytes = New-Object System.Collections.Generic.List[byte]
    foreach ($value in $Values) {
        foreach ($item in [System.Text.Encoding]::Unicode.GetBytes($value)) { [void]$bytes.Add($item) }
        [void]$bytes.Add(0)
        [void]$bytes.Add(0)
    }
    [void]$bytes.Add(0)
    [void]$bytes.Add(0)
    $pairs = New-Object System.Collections.ArrayList
    foreach ($item in $bytes.ToArray()) { [void]$pairs.Add(('{0:x2}' -f $item)) }
    $line = '"' + $Name + '"=hex(7):' + ($pairs -join ',')
    return (Wrap-At -Text $line -Index 59)
}

# constants the installer functions read from their scope
$FxGuid = '{d04e05a6-594b-4fb6-a80d-01af5eed7d1d}'
$ModeGuid = '{d3993a3f-99c2-4402-b5ec-a92a0367664b}'
$SlotIndex = @{ LFX = 1; GFX = 2; SFX = 5; MFX = 6; EFX = 7 }
$SlotOrder = @('EFX', 'MFX', 'SFX', 'LFX')
$ProductKeyName = 'HKLM\SOFTWARE\LibreSpatial'
$ProductKey = 'HKLM:\SOFTWARE\LibreSpatial'
$GuardKey = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Audio'
$GuardValue = 'DisableProtectedAudioDG'
$GuardAbsent = '<absent>'
$ConsentValue = 'ConsentUnsigned'
$RecordPrefix = 'OriginalAPO'
$DllNameValue = 'ApoDllName'
$DllPathValue = 'ApoDllPath'
$DllBaseName = 'LibreSpatialApo'
$RenderRoot = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Render'
$ExitFailure = 1
$ExitDeclined = 1602
$ExitElevationRefused = 1223
$ModeSetValue = '{C18E2F7E-933D-4965-B7D1-1EEF228D2AF3}'
$UsersSid = 'S-1-5-32-545'
$LocalServiceSid = 'S-1-5-19'
$AdminsSid = 'S-1-5-32-544'
$SystemSid = 'S-1-5-18'

$sandboxRoot = Join-Path -Path $env:TEMP -ChildPath ('LibreSpatialTest-' + [guid]::NewGuid().ToString('N'))
$ProgramDataRoot = $sandboxRoot
$BackupRootDefault = Join-Path -Path $sandboxRoot -ChildPath 'backup'
$ConfigDir = Join-Path -Path $sandboxRoot -ChildPath 'config'
$ConfigPath = Join-Path -Path $ConfigDir -ChildPath 'config.json'
$LogDir = Join-Path -Path $sandboxRoot -ChildPath 'logs'
$ApoDir = Join-Path -Path $sandboxRoot -ChildPath 'apo'
$ConfigText = '{"schemaVersion":1,"bypass":false}'
[void][System.IO.Directory]::CreateDirectory($sandboxRoot)

# parse the installer and redefine every function in this session
$tokens = $null
$parseErrors = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($Script, [ref]$tokens, [ref]$parseErrors)
Expect 'installer parses without syntax errors' (@($parseErrors).Count) 0
if (@($parseErrors).Count -gt 0) {
    foreach ($errorItem in $parseErrors) { Write-Host ('  parse: ' + $errorItem.Message) }
    Write-Host ('installer check: ' + $script:Failures + ' failure(s)')
    exit 1
}

$installerText = [System.IO.File]::ReadAllText($Script)
$functionNodes = @($ast.FindAll({ param($node) $node -is [System.Management.Automation.Language.FunctionDefinitionAst] }, $true))
foreach ($node in $functionNodes) { Invoke-Expression $node.Extent.Text }

Expect 'installer defines the target ladder' ([bool](Get-Command -Name Get-LadderSlot -ErrorAction SilentlyContinue)) 'True'
Expect 'installer defines the apply gate' ([bool](Get-Command -Name Get-ApplyGate -ErrorAction SilentlyContinue)) 'True'
Expect 'installer defines the restore step' ([bool](Get-Command -Name Invoke-RestoreOne -ErrorAction SilentlyContinue)) 'True'
Expect 'Open-WriteKey opens the key for writing' (((Get-Command Open-WriteKey).Definition) -match 'OpenSubKey\(\s*\$sub') 'True'

# 1 backup folder shape, never overwritten, administrators and system only
$backupDeviceKey = '679a2456ae354bcaa6bc72dd2e6a9818'
$fixedTime = [datetime]::SpecifyKind([datetime]'2024-01-02T03:04:05', [System.DateTimeKind]::Utc)
$backupPath = New-BackupPath -Root $BackupRootDefault -DeviceKey $backupDeviceKey -When $fixedTime
Expect 'backup path is device key plus utc timestamp' $backupPath (Join-Path (Join-Path $BackupRootDefault $backupDeviceKey) '20240102T030405Z')
[void][System.IO.Directory]::CreateDirectory($backupPath)
$secondPath = New-BackupPath -Root $BackupRootDefault -DeviceKey $backupDeviceKey -When $fixedTime
Expect 'backup path is never reused' $secondPath ($backupPath + '-1')
Expect 'backup folder is administrators and system only' (Get-BackupAclSpec) 'S-1-5-32-544:FullControl;S-1-5-18:FullControl;inheritance:protected'
Expect 'backup folder drops inherited entries' (((Get-Command Set-FolderAcl).Definition) -match 'SetAccessRuleProtection\(\$true,\s*\$false\)') 'True'
Expect 'backup acl delegates to the folder setter' (((Get-Command Set-PrivateFolderAcl).Definition) -match 'Set-FolderAcl') 'True'
Expect 'backup acl passes the backup spec' (((Get-Command Set-PrivateFolderAcl).Definition).Contains('Get-BackupAclSpec')) 'True'
Expect 'config folder is user writable and service readable' (Get-ConfigAclSpec) 'S-1-5-32-545:Modify;S-1-5-19:ReadAndExecute;S-1-5-32-544:FullControl;S-1-5-18:FullControl;inheritance:protected'
Expect 'logs folder is service writable' (Get-LogsAclSpec) 'S-1-5-19:Modify;S-1-5-32-544:FullControl;S-1-5-18:FullControl;inheritance:protected'
Expect 'acl specs come from the well known sids' (($UsersSid + ',' + $LocalServiceSid + ',' + $AdminsSid + ',' + $SystemSid)) 'S-1-5-32-545,S-1-5-19,S-1-5-32-544,S-1-5-18'
$aclDir = Join-Path $sandboxRoot 'acl-probe'
$mySid = ([System.Security.Principal.WindowsIdentity]::GetCurrent()).User.Value
$aclError = ''
try { Set-FolderAcl -Path $aclDir -Spec ((Get-LogsAclSpec) + ';' + $mySid + ':FullControl') } catch { $aclError = $_.Exception.InnerException.Message }
Expect 'folder acl applies a sid spec to a real folder' $aclError ''
if ($aclError -eq '') {
$aclInfo = Get-Acl -LiteralPath $aclDir
Expect 'folder acl protects the folder from inheritance' $aclInfo.AreAccessRulesProtected 'True'
Expect 'folder acl applies one rule per spec entry' (@($aclInfo.Access).Count) 4
Expect 'folder acl grants the local service modify' (@($aclInfo.Access | Where-Object { ($_.IdentityReference.Translate([System.Security.Principal.SecurityIdentifier]).Value -eq $LocalServiceSid) -and ($_.AccessControlType -eq 'Allow') }).Count) 1
}

# 2 config created only when absent, never rewritten
Expect 'config is created when absent' (Write-ConfigFile -Path $ConfigPath) 'created'
Expect 'config holds schemaVersion 1 and bypass false' (([System.IO.File]::ReadAllText($ConfigPath)).Trim()) '{"schemaVersion":1,"bypass":false}'
$configBytes = [System.IO.File]::ReadAllBytes($ConfigPath)
Expect 'config is utf8 without a byte order mark' ($configBytes[0]) 123
Expect 'config bytes are the exact contract text' ([System.Text.Encoding]::UTF8.GetString($configBytes)) '{"schemaVersion":1,"bypass":false}'
Expect 'config has no trailing newline' ((($configBytes[$configBytes.Length - 1] -eq 10) -or ($configBytes[$configBytes.Length - 1] -eq 13))) 'False'
Expect 'config write leaves no temporary file' (@(Get-ChildItem -LiteralPath $ConfigDir -Filter '*.tmp-*' -Force -ErrorAction SilentlyContinue).Count) 0
Expect 'config write refuses a reparse point' (((Get-Command Write-ConfigFile).Definition).Contains('Assert-NoReparsePoint')) 'True'
[System.IO.File]::WriteAllText($ConfigPath, '{"schemaVersion":9,"user":"kept"}', (New-Object System.Text.UTF8Encoding($false)))
Expect 'config is kept when present' (Write-ConfigFile -Path $ConfigPath) 'kept'
Expect 'config keeps the user content' ([System.IO.File]::ReadAllText($ConfigPath)) '{"schemaVersion":9,"user":"kept"}'
Expect 'installer carries the exact default config text' ($installerText.Contains('{"schemaVersion":1,"bypass":false}')) 'True'

# 3 slot ladder EFX, MFX, SFX, LFX
$clsid = '{7F3C1A52-9B21-4A11-8E5E-2C44911D6AE0}'
Expect 'ladder prefers EFX when it holds an effect' (Get-LadderSlot -SlotValues @{ EFX = @('{aaaa}'); MFX = @('{1111}'); SFX = @(); LFX = @() }) 'EFX'
Expect 'ladder skips an empty EFX' (Get-LadderSlot -SlotValues @{ EFX = @(); MFX = @('{1111}'); SFX = @('{2222}'); LFX = @() }) 'MFX'
Expect 'ladder falls back to SFX' (Get-LadderSlot -SlotValues @{ EFX = $null; MFX = @(); SFX = @('{2222}'); LFX = @('{3333}') }) 'SFX'
Expect 'ladder falls back to LFX' (Get-LadderSlot -SlotValues @{ EFX = $null; MFX = $null; SFX = @(); LFX = @('{3333}') }) 'LFX'
Expect 'ladder reports no slot when every slot is empty' (Get-LadderSlot -SlotValues @{ EFX = @(); MFX = $null; SFX = @(''); LFX = @() }) ''

# 4 refuse before writing anything
$occupied = @{ EFX = @(); MFX = @($clsid); SFX = @('{2222}'); LFX = @() }
$pre = Test-InstallPrecondition -SlotValues $occupied -ClsidArg $clsid -LadderSlot 'MFX'
Expect 'refuse when any slot already holds our clsid' $pre.Ok 'False'
Expect 'refusal names the slot holding our clsid' ($pre.Reason -like '*MFX*') 'True'
$emptySlots = @{ EFX = $null; MFX = $null; SFX = $null; LFX = $null }
$pre = Test-InstallPrecondition -SlotValues $emptySlots -ClsidArg $clsid -LadderSlot ''
Expect 'refuse when no slot holds any effect' $pre.Ok 'False'
$freeSlots = @{ EFX = @(); MFX = @('{2222}'); SFX = @(); LFX = @() }
$pre = Test-InstallPrecondition -SlotValues $freeSlots -ClsidArg $clsid -LadderSlot 'MFX'
Expect 'accept a free target slot' $pre.Ok 'True'
$applyBody = (Get-Command Invoke-Apply).Definition
$preIndex = $applyBody.IndexOf('Test-InstallPrecondition')
$writeIndex = $applyBody.IndexOf('Set-MultiString')
Expect 'apply checks preconditions before writing' (($preIndex -ge 0) -and ($writeIndex -gt $preIndex)) 'True'

# 5 versioned dll name and attribution
Expect 'dll is registered under a versioned name' (Get-VersionedDllName -FileName 'LibreSpatialApo.dll' -Version '1.2.3.4') 'LibreSpatialApo-1.2.3.4.dll'
Expect 'versioned name is not the fixed name' ((Get-VersionedDllName -FileName 'LibreSpatialApo.dll' -Version '1.2.3.4') -cne 'LibreSpatialApo.dll') 'True'
Expect 'versioned name survives a padded version' (Get-VersionedDllName -FileName 'LibreSpatialApo.dll' -Version '1.2.3.4 (build 7)') 'LibreSpatialApo-1.2.3.47.dll'
Expect 'attribution accepts our dll' (Test-AttributedDll -Path 'C:\ProgramData\LibreSpatial\apo\LibreSpatialApo-1.2.3.4.dll') 'True'
Expect 'attribution rejects a foreign dll' (Test-AttributedDll -Path 'C:\Windows\System32\vinyl.dll') 'False'

# 6 unregister keeps what it cannot attribute, verify throws, restart in finally
Expect 'clsid attribution keeps a foreign server' (Get-ClsidAttribution -ServerPath 'C:\Windows\System32\vinyl.dll') 'foreign'
Expect 'clsid attribution owns our server' (Get-ClsidAttribution -ServerPath 'C:\ProgramData\LibreSpatial\apo\LibreSpatialApo-1.0.0.0.dll') 'ours'
Expect 'unregister removes only attributed entries' (((Get-Command Remove-AttributedClsid).Definition).Contains('-ne ''ours''')) 'True'
Expect 'verify throws on failure' (((Get-Command Invoke-Verify).Definition).Contains('throw (''verify failed')) 'True'
Expect 'unregister runs the restart helper' (((Get-Command Invoke-Unregister).Definition).Contains('Invoke-WithRestart')) 'True'
Expect 'restart sits in a finally block' (((Get-Command Invoke-WithRestart).Definition) -match 'finally\s*\{\s*Restart-AudioService') 'True'
$script:restartCalls = 0
function Restart-AudioService { param([switch]$NoRestart) $script:restartCalls = $script:restartCalls + 1 }
$rethrown = $false
try { Invoke-WithRestart -Body { throw 'forced failure' } } catch { $rethrown = $true }
Expect 'restart runs while the body throws' $script:restartCalls 1
Expect 'the failure is raised after the restart' $rethrown 'True'

# 7 restore uses the recorded path, never a fixed folder
$restoreError = ''
try { Invoke-RestoreOne -DeviceKey 'abc' -Record 'SFX||C:\nope\backup-xyz|LibreSpatialApo-1.0.0.0.dll|HKLM:\X' } catch { $restoreError = $_.Exception.Message }
Expect 'restore uses the recorded backup path' ($restoreError -like '*C:\nope\backup-xyz*') 'True'
Expect 'restore has no fixed backup folder' ($installerText.Contains('apo-backup')) 'False'
$record = Format-OriginalRecord -SlotName 'MFX' -Displaced '{2222}' -BackupPath 'C:\ProgramData\LibreSpatial\backup\abc\20240102T030405Z' -DllName 'LibreSpatialApo-1.0.0.0.dll' -FxKey 'HKLM:\X'
$parsedRecord = Read-OriginalRecord -Text $record
Expect 'install record keeps the backup path' $parsedRecord.backup 'C:\ProgramData\LibreSpatial\backup\abc\20240102T030405Z'
Expect 'install record keeps the slot' $parsedRecord.slot 'MFX'

# 9b the guard record restores a DWORD and deletes an absent value (review I4/I8)
$guardSandbox = 'HKCU:\Software\LibreSpatialTest-' + [guid]::NewGuid().ToString('N')
New-Item -Path $guardSandbox -Force | Out-Null
$savedGuardKey = $GuardKey
$savedProductKey = $ProductKey
$GuardKey = $guardSandbox
$ProductKey = $guardSandbox
$guardAbsentError = ''
$guardAbsentRecord = ''
try {
$guardAbsentRecord = Save-GuardRecord -CurrentValue (Get-GuardValue)
[void](Set-DwordValue -Path $guardSandbox -Name $GuardValue -Value 1)
[void](Restore-Guard -Recorded $guardAbsentRecord)
} catch { $guardAbsentError = $_.Exception.Message }
Expect 'an absent guard is recorded and restored (review I4)' $guardAbsentError ''
Expect 'an absent guard record deletes the value' ($null -eq (Get-RegValue -Path $guardSandbox -Name $GuardValue)) 'True'
Remove-ItemProperty -Path $guardSandbox -Name $GuardValue -ErrorAction SilentlyContinue
$guardDwordError = ''
$guardDwordRecord = ''
$guardKind = 'missing'
$guardRestored = -1
try {
$guardDwordRecord = Save-GuardRecord -CurrentValue (Get-GuardValue)
Remove-ItemProperty -Path $guardSandbox -Name $GuardValue -ErrorAction SilentlyContinue
[void](Set-DwordValue -Path $guardSandbox -Name $GuardValue -Value 1)
$guardKind = (Get-Item -LiteralPath $guardSandbox).GetValueKind($GuardValue).ToString()
$guardRestored = [int](Get-RegValue -Path $guardSandbox -Name $GuardValue)
} catch { $guardDwordError = $_.Exception.Message }
Expect 'the guard is written as a DWORD (review I8)' ($guardDwordError + '|' + $guardKind) '|DWord'
Expect 'the guard value stays 1' $guardRestored 1
$guardNumericError = ''
$guardNumericKind = 'missing'
$guardNumericValue = -1
try {
[void](Set-DwordValue -Path $guardSandbox -Name $GuardValue -Value 1)
[void](Restore-Guard -Recorded '0')
$guardNumericKind = (Get-Item -LiteralPath $guardSandbox).GetValueKind($GuardValue).ToString()
$guardNumericValue = [int](Get-RegValue -Path $guardSandbox -Name $GuardValue)
} catch { $guardNumericError = $_.Exception.Message }
Expect 'a numeric guard record is executed, not only parsed' ($guardNumericError + '|' + $guardNumericKind + '|' + $guardNumericValue) '|DWord|0'
$guardRestoreOneBody = (Get-Command Invoke-RestoreOne).Definition
Expect 'restore restores the guard from the record' ($guardRestoreOneBody.Contains('Restore-GuardFromRecord')) 'True'
$guardUnregisterBody = (Get-Command Invoke-Unregister).Definition
Expect 'unregister restores the guard through the same helper' ($guardUnregisterBody.Contains('Restore-GuardFromRecord')) 'True'
$guardApplyBody = (Get-Command Invoke-Apply).Definition
Expect 'apply sets the guard as a DWORD' ($guardApplyBody.Contains('Set-DwordValue')) 'True'
Remove-Item -LiteralPath $guardSandbox -Recurse -Force -ErrorAction SilentlyContinue
$GuardKey = $savedGuardKey
$ProductKey = $savedProductKey

# 8 consent codes and the consent record
Expect 'declined unsigned install returns 1602' (Get-ApplyGate -Unsigned -Consent '' -IsAdmin $true) 1602
Expect 'refused elevation returns 1223' (Get-ApplyGate -Unsigned -Consent '1' -IsAdmin $false) 1223
Expect 'consented unsigned install passes' (Get-ApplyGate -Unsigned -Consent '1' -IsAdmin $true) 0
Expect 'signed install passes' (Get-ApplyGate -Consent '' -IsAdmin $true) 0
Expect 'apply returns 1602 before touching anything' (Invoke-Apply -AllowUnsignedArg -ConsentArg '' -IsAdminArg $true) 1602
Expect 'apply returns 1223 before touching anything' (Invoke-Apply -AllowUnsignedArg -ConsentArg '1' -IsAdminArg $false) 1223
$unsignedIndex = $applyBody.IndexOf('if ($AllowUnsignedArg)')
$consentIndex = $applyBody.IndexOf('$ConsentValue')
Expect 'consent record is written inside the unsigned branch' (($unsignedIndex -ge 0) -and ($consentIndex -gt $unsignedIndex)) 'True'

# probe stays read only
$probeBody = (Get-Command Invoke-Probe).Definition
Expect 'probe writes no registry value' (($probeBody.Contains('Set-StringValue')) -or ($probeBody.Contains('Set-MultiString')) -or ($probeBody.Contains('reg.exe export'))) 'False'

# registry export parsing, utf-16 le with a wrapped hex(7) value
$fxPath = 'HKEY_LOCAL_MACHINE\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Render\{abc}\FxProperties'
$sfxValue = '{C9453E73-8C5C-4463-9984-AF8BAB2F5447}'
$mfxValue = '{13AB3EBD-137E-4903-9D89-60BE8277FD17}'
$exportPath = Join-Path $sandboxRoot 'synthetic.reg'
$exportLines = New-Object System.Collections.ArrayList
[void]$exportLines.Add('Windows Registry Editor Version 5.00')
[void]$exportLines.Add('')
[void]$exportLines.Add('[' + $fxPath + ']')
[void]$exportLines.Add((New-Hex7Line -Name ($FxGuid + ',5') -Values @($sfxValue)))
[void]$exportLines.Add((New-Hex7Line -Name ($FxGuid + ',6') -Values @($mfxValue)))
[void]$exportLines.Add((New-Hex7Line -Name ($ModeGuid + ',5') -Values @('{C18E2F7E-933D-4965-B7D1-1EEF228D2AF3}')))
[void]$exportLines.Add('')
[void]$exportLines.Add('[' + $fxPath + '\Subkey]')
[void]$exportLines.Add((New-Hex7Line -Name ($FxGuid + ',1') -Values @('{99999999-9999-9999-9999-999999999999}')))
$exportText = $exportLines -join ([string][char]13 + [string][char]10)
[System.IO.File]::WriteAllText($exportPath, $exportText, [System.Text.Encoding]::Unicode)
$synthetic = Read-RegBackup -Path $exportPath
Expect 'synthetic export parses the sfx slot' (@($synthetic.SFX) -join ',') $sfxValue
Expect 'synthetic export parses the mfx slot' (@($synthetic.MFX) -join ',') $mfxValue
Expect 'synthetic export ignores subkey values' ($synthetic.ContainsKey('LFX')) 'False'
Expect 'synthetic export reads only the effect slots' ((@($synthetic.Keys) | Sort-Object) -join ',') 'MFX,SFX'
Expect 'slot value name is the effect property key' (Get-SlotValueName -SlotName 'EFX') ($FxGuid + ',7')
Expect 'ladder runs on the synthetic export' (Get-LadderSlot -SlotValues $synthetic) 'MFX'
Expect 'registry paths are normalised' (ConvertTo-PsPath 'HKEY_LOCAL_MACHINE\SOFTWARE\LibreSpatial') 'HKLM:\SOFTWARE\LibreSpatial'
Expect 'installer writes no root config file' ($installerText.Contains('build\apo-backup')) 'False'

# 3 target pinning: a pinned id wins over the default device
$fakeEndpoints = @(
    (New-Object psobject -Property @{ Id = '{0.0.0.00000000}.{aaaaaaaa-0000-0000-0000-000000000001}'; Guid = '{aaaaaaaa-0000-0000-0000-000000000001}'; Name = 'A'; Default = $true }),
    (New-Object psobject -Property @{ Id = '{0.0.0.00000000}.{bbbbbbbb-0000-0000-0000-000000000002}'; Guid = '{bbbbbbbb-0000-0000-0000-000000000002}'; Name = 'B'; Default = $false })
)
$pinArg = Resolve-TargetEndpoint -EndpointGuidArg '{bbbbbbbb-0000-0000-0000-000000000002}' -EnvironmentValue '{aaaaaaaa-0000-0000-0000-000000000001}' -Endpoints $fakeEndpoints
Expect 'pinned endpoint wins over the default' $pinArg.Endpoint.Name 'B'
Expect 'command line pinning wins over the environment' $pinArg.Source 'command line'
$pinEnv = Resolve-TargetEndpoint -EnvironmentValue '{0.0.0.00000000}.{bbbbbbbb-0000-0000-0000-000000000002}' -Endpoints $fakeEndpoints
Expect 'TARGET_ENDPOINT pins the device through its full id' $pinEnv.Endpoint.Name 'B'
Expect 'environment pinning is named in the choice' $pinEnv.Source 'TARGET_ENDPOINT'
$pinDefault = Resolve-TargetEndpoint -Endpoints $fakeEndpoints
Expect 'unpinned install follows the default device' $pinDefault.Endpoint.Name 'A'
$pinMissing = Resolve-TargetEndpoint -EndpointGuidArg '{cccccccc-0000-0000-0000-000000000003}' -Endpoints $fakeEndpoints
Expect 'an unknown pin reports no target' ([bool]$pinMissing.Endpoint) 'False'

# 9 mode set value, journal order and the restart guard
Expect 'mode set value is the signed off guid' $ModeSetValue '{C18E2F7E-933D-4965-B7D1-1EEF228D2AF3}'
Expect 'mode set value name is the mode property key' (Get-ModeSetValueName -SlotName 'EFX') ($ModeGuid + ',7')
$modeThrow = 'no throw'
try { [void](Get-ModeSetValueName -SlotName 'BOGUS') } catch { $modeThrow = 'threw' }
Expect 'mode set value name rejects an unknown slot' $modeThrow 'threw'
Expect 'mode presence is false without a key' (Get-ModeSetPresent -FxKey '' -SlotName 'EFX') 'False'
Expect 'mode presence reads the mode property name' (((Get-Command Get-ModeSetPresent).Definition).Contains('Get-ModeSetValueName')) 'True'
$modeReadIndex = $applyBody.IndexOf('Get-ModeSetPresent')
$backupCallIndex = $applyBody.IndexOf('Save-Backup -Root')
Expect 'apply reads the mode value before the backup' (($modeReadIndex -ge 0) -and ($backupCallIndex -gt $modeReadIndex)) 'True'
Expect 'apply passes mode presence to the backup' ($applyBody.Contains('-ModePresent $modePresent')) 'True'
Expect 'apply writes the mode value only when absent' (($applyBody.Contains('if (-not $modePresent)')) -and ($applyBody.Contains('Set-MultiString -Path $fxKey -Name $modeName'))) 'True'
Expect 'apply journals the mode value for undo' ($applyBody.Contains("Kind = 'mode'")) 'True'
Expect 'apply journals the dll name and path for undo' (($applyBody.Contains('$DllNameValue; Value')) -and ($applyBody.Contains('$DllPathValue; Value'))) 'True'
Expect 'apply refuses a pinned slot that holds no effect' ($applyBody.Contains('holds no effect')) 'True'
Expect 'apply sets the config folder acl' ($applyBody.Contains('Set-FolderAcl -Path $ConfigDir -Spec (Get-ConfigAclSpec)')) 'True'
Expect 'apply sets the logs folder acl' ($applyBody.Contains('Set-FolderAcl -Path $LogDir -Spec (Get-LogsAclSpec)')) 'True'
Expect 'apply guards the config path against a reparse point' ($applyBody.Contains('Assert-NoReparsePoint -Path $ConfigDir')) 'True'
$finallyIndex = $applyBody.IndexOf('finally {')
$applyRestartIndex = $applyBody.LastIndexOf('Restart-AudioService')
Expect 'apply restarts the service from the finally block' (($finallyIndex -ge 0) -and ($applyRestartIndex -gt $finallyIndex)) 'True'
Expect 'apply restarts only after a write' ($applyBody.Contains('if ($journal.Count -gt 0)')) 'True'
$undoBody = (Get-Command Undo-Journal).Definition
Expect 'undo removes a journaled mode value' (($undoBody.Contains("'mode'")) -and ($undoBody.Contains('Remove-Value'))) 'True'
$restoreBody = (Get-Command Invoke-RestoreOne).Definition
Expect 'restore drops the mode value it added' (($restoreBody.Contains('modePresent')) -and ($restoreBody.Contains('Get-ModeSetValueName'))) 'True'
$reparseError = ''
try { Assert-NoReparsePoint -Path $sandboxRoot } catch { $reparseError = $_.Exception.Message }
Expect 'reparse point check passes a clean path' $reparseError ''
Expect 'reparse point check looks for the attribute' (((Get-Command Assert-NoReparsePoint).Definition).Contains('ReparsePoint')) 'True'

# 9b a slot that holds exactly one CLSID, under the strict mode RunAction uses (review I1)
$strictRoot = 'HKCU:\Software\LibreSpatialTest-' + [guid]::NewGuid().ToString('N')
$strictFxKey = Join-Path $strictRoot 'FxProperties'
New-Item -Path $strictFxKey -Force | Out-Null
New-ItemProperty -Path $strictFxKey -Name (Get-SlotValueName -SlotName 'LFX') -PropertyType MultiString -Value @('{11111111-2222-3333-4444-555555555555}') -Force | Out-Null
$runActionText = [System.IO.File]::ReadAllText((Join-Path (Split-Path -Path $Script -Parent) 'wix\RunAction.ps1'))
Expect 'run action turns strict mode on for the installer' ($runActionText.Contains('Set-StrictMode -Version Latest')) 'True'
Set-StrictMode -Version Latest
$strictSlotError = ''
$strictSlot = $null
try { $strictSlot = Get-SlotValues -FxKey $strictFxKey -SlotName 'LFX' } catch { $strictSlotError = $_.Exception.Message }
Set-StrictMode -Off
Remove-Item -Path $strictRoot -Recurse -Force -ErrorAction SilentlyContinue
Expect 'a slot holding one CLSID survives strict mode (review I1)' $strictSlotError ''
Expect 'a single slot value is still returned as an array' (@($strictSlot).Count) 1
# 9c every custom action runs the 64-bit PowerShell (review I2)
$productWxs = [System.IO.File]::ReadAllText((Join-Path (Split-Path -Path $Script -Parent) 'wix\Product.wxs'))
$systemFolderUses = ([regex]::Matches($productWxs, '\[SystemFolder\]')).Count
Expect 'the package never uses the 32-bit SystemFolder' $systemFolderUses 0
$system64Uses = ([regex]::Matches($productWxs, '\[System64Folder\]')).Count
Expect 'every custom action uses System64Folder' $system64Uses 8

# 10 backup path shape, collision suffix and an unbound timestamp
$stampRoot = Join-Path $sandboxRoot 'stamp-probe'
$utcStamp = New-Object System.DateTime(2026, 1, 2, 3, 4, 5, [System.DateTimeKind]::Utc)
$stampFirst = New-BackupPath -Root $stampRoot -DeviceKey 'dev' -When $utcStamp
Expect 'backup path uses the device key and a utc stamp' $stampFirst ($stampRoot + '\dev\20260102T030405Z')
[void][System.IO.Directory]::CreateDirectory($stampFirst)
$stampSecond = New-BackupPath -Root $stampRoot -DeviceKey 'dev' -When $utcStamp
Expect 'backup path never reuses an existing folder' $stampSecond ($stampRoot + '\dev\20260102T030405Z-1')
$stampError = ''
try { [void](New-BackupPath -Root $stampRoot -DeviceKey 'dev-two') } catch { $stampError = $_.Exception.Message }
Expect 'backup path accepts an unbound timestamp' $stampError ''

# 11 backup state records the mode presence
$script:privateCalls = 0
function Set-PrivateFolderAcl { param([string]$Path) $script:privateCalls = $script:privateCalls + 1 }
$stateError = ''
$statePath = ''
try { $statePath = Save-Backup -Root (Join-Path $sandboxRoot 'state-backup') -DeviceKey 'abc' -FxKey '' -SlotName 'MFX' -SlotValues @{ MFX = @('{2222}') } -ModePresent $false } catch { $stateError = $_.Exception.Message }
Expect 'backup state is written next to the export' $stateError ''
if ($stateError -eq '') {
$stateJson = Get-Content -LiteralPath (Join-Path $statePath 'state.json') -Raw | ConvertFrom-Json
Expect 'backup state records the mode presence' ([bool]$stateJson.modePresent) 'False'
Expect 'backup state records the chosen slot' $stateJson.slot 'MFX'
Expect 'backup state records the device' $stateJson.device 'abc'
Expect 'backup state keeps the displaced value' (@($stateJson.values.MFX) -join ',') '{2222}'
}
Expect 'backup narrows the folder acl' $script:privateCalls 1
$stateDefaultError = ''
$stateDefault = ''
try { $stateDefault = Save-Backup -Root (Join-Path $sandboxRoot 'state-backup-default') -DeviceKey 'def' -FxKey '' -SlotName 'SFX' -SlotValues @{ SFX = @('{5555}') } } catch { $stateDefaultError = $_.Exception.Message }
Expect 'backup state defaults without an explicit mode presence' $stateDefaultError ''
if ($stateDefaultError -eq '') {
$stateDefaultJson = Get-Content -LiteralPath (Join-Path $stateDefault 'state.json') -Raw | ConvertFrom-Json
Expect 'backup state defaults the mode presence to true' ([bool]$stateDefaultJson.modePresent) 'True'
}

# 12 apply refuses a pinned slot with nothing in it, without writing
function Get-Endpoints {
    return @((New-Object psobject -Property @{ Id = '{0.0.0.00000000}.{deadbeef-0000-0000-0000-000000000000}'; Guid = '{deadbeef-0000-0000-0000-000000000000}'; Name = 'fake'; Default = $true; FxKey = 'HKCU:\Software\LibreSpatialTest\__absent__' }))
}
$pinnedRefusal = Invoke-Apply -SlotArg 'EFX' -ApplyArg -IsAdminArg $true
Expect 'apply refuses a pinned empty slot before any write' $pinnedRefusal 1

# 12b the product folders are created and protected before the installer writes (review I3)
$productRoot = Join-Path $sandboxRoot 'product-root'
$productBackup = Join-Path $sandboxRoot 'product-backup'
$productApo = Join-Path $sandboxRoot 'product-apo'
$productError = ''
try { Initialize-ProductFolders -Root $productRoot -Backup $productBackup -Apo $productApo } catch { $productError = $_.Exception.Message }
Expect 'the product folders are created before any write (review I3)' (($productError -eq '') -and ([System.IO.Directory]::Exists($productRoot)) -and ([System.IO.Directory]::Exists($productBackup)) -and ([System.IO.Directory]::Exists($productApo))) 'True'
if ($productError -eq '') {
foreach ($productFolder in @($productRoot, $productBackup, $productApo)) {
$productAcl = Get-Acl -LiteralPath $productFolder
Expect ('the folder acl is protected: ' + (Split-Path -Leaf $productFolder)) ([bool]$productAcl.AreAccessRulesProtected) 'True'
$productRules = @($productAcl.Access | Where-Object { -not $_.IsInherited } | ForEach-Object { $_.IdentityReference.Translate([System.Security.Principal.SecurityIdentifier]).Value })
Expect ('only SYSTEM and Administrators keep full control: ' + (Split-Path -Leaf $productFolder)) ((@($productRules | Sort-Object) -join ',') -eq 'S-1-5-18,S-1-5-32-544') 'True'
}
}
$refusedOwner = ''
try { Assert-AdminFolderOwner -Path $productRoot -OwnerSid 'S-1-5-32-545' } catch { $refusedOwner = $_.Exception.Message }
Expect 'a folder owned by a user is refused (review I3)' ($refusedOwner.Contains('not owned by SYSTEM or Administrators')) 'True'
$acceptedOwner = ''
try { Assert-AdminFolderOwner -Path $productRoot -OwnerSid 'S-1-5-18' } catch { $acceptedOwner = $_.Exception.Message }
Expect 'a folder owned by SYSTEM is accepted' $acceptedOwner ''
foreach ($productFolder in @($productRoot, $productBackup, $productApo)) {
    if ([System.IO.Directory]::Exists($productFolder)) {
        try { Set-FolderAcl -Path $productFolder -Spec 'S-1-5-32-545:FullControl' } catch { }
    }
}
Remove-Item -LiteralPath $productRoot, $productBackup, $productApo -Recurse -Force -ErrorAction SilentlyContinue
$applyFolderBody = (Get-Command Invoke-Apply).Definition
Expect 'apply prepares the product folders before it writes' (($applyFolderBody.Contains('Initialize-ProductFolders')) -and ($applyFolderBody.IndexOf('Initialize-ProductFolders') -lt $applyFolderBody.IndexOf('Save-Backup'))) 'True'

# 13 repoint moves the install record to a new dll without touching the slot
$repointBody = (Get-Command Invoke-Repoint).Definition
$keyBody = (Get-Command Remove-ProductKey).Definition
$unregisterBody = (Get-Command Invoke-Unregister).Definition
Expect 'repoint is dispatched by the action switch' ($installerText.Contains("'Repoint'")) 'True'
Expect 'repoint registers through the installed dll helper' ($repointBody.Contains('Register-InstalledDll')) 'True'
Expect 'repoint points the record at the new dll' (($repointBody.Contains('$DllNameValue')) -and ($repointBody.Contains('$DllPathValue')) -and ($repointBody.Contains('Format-OriginalRecord'))) 'True'
Expect 'repoint never writes a slot value' ($repointBody.Contains('Set-MultiString')) 'False'
$repointGateIndex = $repointBody.IndexOf('Get-ApplyGate')
$repointReadIndex = $repointBody.IndexOf('Get-OriginalRecords')
Expect 'repoint gates before it reads the record' (($repointGateIndex -ge 0) -and ($repointGateIndex -lt $repointReadIndex)) 'True'
Expect 'repoint restarts before it verifies' (($repointBody.IndexOf('Restart-AudioService') -ge 0) -and ($repointBody.IndexOf('Restart-AudioService') -lt $repointBody.IndexOf('Invoke-Verify'))) 'True'
Expect 'repoint never rolls back the clsid registration' ($repointBody.Contains('Undo-Journal')) 'False'
Expect 'repoint refuses without an install record' (((Get-Command Resolve-RepointRecord).Definition).Contains('a fresh install uses Apply')) 'True'
Expect 'the key deletion is guarded by our own subkey' ($keyBody.Contains('$ProductSubKey')) 'True'
Expect 'the record subkey goes before the product key' (($keyBody.IndexOf('$RecordPrefix') -ge 0) -and ($keyBody.IndexOf('$RecordPrefix') -lt $keyBody.LastIndexOf('reg.exe delete'))) 'True'
Expect 'unregister deletes the key after the values' ($unregisterBody.IndexOf('Remove-ProductKey') -gt $unregisterBody.IndexOf('Remove-Value -Path $ProductKey -Name $GuardValue')) 'True'
Expect 'unregister warns instead of failing on a denied delete' ($unregisterBody.Contains('could not delete')) 'True'
Expect 'the journal deletes the key on rollback' (((Get-Command Undo-Journal).Definition).Contains('Remove-ProductKey')) 'True'

$repointClsid = '{7F3C1A52-9B21-4A11-8E5E-2C44911D6AE0}'
$repointKey = '{aaaaaaaa-0000-0000-0000-000000000001}'
$repointRecord = Format-OriginalRecord -SlotName 'MFX' -Displaced '{2222}' -BackupPath 'C:\ProgramData\LibreSpatial\backup\abc\20240102T030405Z' -DllName 'LibreSpatialApo-1.0.0.0.dll' -FxKey 'HKLM:\X\FxProperties'
$repointDll = Join-Path $ApoDir 'LibreSpatialApo-1.2.3.4.dll'
[void][System.IO.Directory]::CreateDirectory($ApoDir)
[System.IO.File]::WriteAllText($repointDll, 'offline stub')
$script:repointRecords = New-Object 'System.Collections.Specialized.OrderedDictionary'
$script:repointRegistered = New-Object System.Collections.ArrayList
$script:repointWrites = New-Object System.Collections.ArrayList
$script:repointSlotWrites = New-Object System.Collections.ArrayList
$script:repointVerify = 0
$script:repointRestarts = 0
$script:repointNoRestart = $null
function Get-OriginalRecords { return $script:repointRecords }
function Get-SlotValues { param([string]$FxKey, [string]$SlotName) return @($repointClsid) }
function Register-InstalledDll { param([string]$Path) [void]$script:repointRegistered.Add($Path) }
function Set-StringValue { param([string]$Path, [string]$Name, $Value) [void]$script:repointWrites.Add($Name + '=' + $Value) }
function Set-MultiString { param([string]$Path, [string]$Name, $Values) [void]$script:repointSlotWrites.Add($Name) }
function Invoke-Verify { param([string]$ClsidArg) $script:repointVerify = $script:repointVerify + 1 }
function Restart-AudioService { param([switch]$NoRestart) $script:repointRestarts = $script:repointRestarts + 1; $script:repointNoRestart = [bool]$NoRestart }

$repointUnsigned = Invoke-Repoint -DllPathArg $repointDll -ClsidArg $repointClsid -AllowUnsignedArg -ConsentArg '' -IsAdminArg $true
Expect 'repoint declined unsigned returns 1602' $repointUnsigned 1602
$repointElevation = Invoke-Repoint -DllPathArg $repointDll -ClsidArg $repointClsid -AllowUnsignedArg -ConsentArg '1' -IsAdminArg $false
Expect 'repoint refused elevation returns 1223' $repointElevation 1223
Expect 'a refused repoint registers nothing' $script:repointRegistered.Count 0
Expect 'a refused repoint writes nothing' $script:repointWrites.Count 0

$repointNoRecord = Invoke-Repoint -DllPathArg $repointDll -ClsidArg $repointClsid -IsAdminArg $true
Expect 'repoint without a record is refused' $repointNoRecord 1
Expect 'repoint without a record registers nothing' $script:repointRegistered.Count 0

$script:repointRecords[$repointKey] = $repointRecord
$repointDryRun = Invoke-Repoint -DllPathArg $repointDll -ClsidArg $repointClsid -IsAdminArg $true
Expect 'repoint is a dry run without -Apply' $repointDryRun 0
Expect 'the repoint dry run registers nothing' $script:repointRegistered.Count 0
Expect 'the repoint dry run writes nothing' $script:repointWrites.Count 0
Expect 'the repoint dry run restarts nothing' $script:repointRestarts 0

$repointApplied = Invoke-Repoint -DllPathArg $repointDll -ClsidArg $repointClsid -ApplyArg -IsAdminArg $true
Expect 'repoint applies cleanly' $repointApplied 0
Expect 'repoint registers the new dll once' $script:repointRegistered.Count 1
Expect 'repoint registers the given path' ([string]$script:repointRegistered[0]) $repointDll
$repointWriteText = $script:repointWrites -join ';'
Expect 'repoint writes the new dll name' ($repointWriteText.Contains('ApoDllName=LibreSpatialApo-1.2.3.4.dll')) 'True'
Expect 'repoint writes the new dll path' ($repointWriteText.Contains('ApoDllPath=' + $repointDll)) 'True'
Expect 'repoint never writes the slot' $script:repointSlotWrites.Count 0
Expect 'repoint restarts once after a write' $script:repointRestarts 1
Expect 'repoint verifies after a write' $script:repointVerify 1
$repointRecordText = [string](@($script:repointWrites | Where-Object { ([string]$_).StartsWith('OriginalAPO\') })[0])
$repointRecordAfter = Read-OriginalRecord -Text $repointRecordText.Substring($repointRecordText.IndexOf('=') + 1)
Expect 'repoint keeps the slot in the record' $repointRecordAfter.slot 'MFX'
Expect 'repoint moves the record to the new dll' $repointRecordAfter.dll 'LibreSpatialApo-1.2.3.4.dll'
Expect 'repoint keeps the displaced value in the record' $repointRecordAfter.displaced '{2222}'

$script:repointRestarts = 0
$repointQuiet = Invoke-Repoint -DllPathArg $repointDll -ClsidArg $repointClsid -ApplyArg -NoRestartArg -IsAdminArg $true
Expect 'repoint honours -NoRestart' $script:repointQuiet 0
Expect 'repoint names the quiet restart' $script:repointNoRestart 'True'

function Get-SlotValues { param([string]$FxKey, [string]$SlotName) return @('{99999999-9999-9999-9999-999999999999}') }
$script:repointRegistered.Clear()
$repointForeign = Invoke-Repoint -DllPathArg $repointDll -ClsidArg $repointClsid -ApplyArg -IsAdminArg $true
Expect 'repoint refuses a slot that is not ours' $repointForeign 1
Expect 'the foreign slot refusal registers nothing' $script:repointRegistered.Count 0

function Get-SlotValues { param([string]$FxKey, [string]$SlotName) return @($repointClsid) }
function Invoke-Verify { param([string]$ClsidArg) throw 'verify failed: forced' }
$script:repointRestarts = 0
$repointVerifyFailed = Invoke-Repoint -DllPathArg $repointDll -ClsidArg $repointClsid -ApplyArg -IsAdminArg $true
Expect 'a failed verify fails the repoint' $repointVerifyFailed 1
Expect 'a failed verify still restarted the service' $script:repointRestarts 1
function Invoke-Verify { param([string]$ClsidArg) $script:repointVerify = $script:repointVerify + 1 }

# 13b verify follows the repoint, a failed repoint is undone (review I5/I6)
$verifyDefinition = @($ast.FindAll({ param($node) ($node -is [System.Management.Automation.Language.FunctionDefinitionAst]) -and ($node.Name -eq 'Invoke-Verify') }, $true))[0]
Invoke-Expression $verifyDefinition.Extent.Text
$i5Key = 'HKCU:\Software\LibreSpatialTest-' + [guid]::NewGuid().ToString('N')
New-Item -Path $i5Key -Force | Out-Null
$i5SavedKey = $ProductKey
$i5SavedApo = $ApoDir
$i5ApoDir = Join-Path $sandboxRoot 'verify-apo'
$i5Elsewhere = Join-Path $sandboxRoot 'verify-elsewhere'
[void][System.IO.Directory]::CreateDirectory($i5ApoDir)
[void][System.IO.Directory]::CreateDirectory($i5Elsewhere)
# Verify also proves the service may read the folder; a temp folder under the user profile grants
# no reader group by inheritance, so the fixture grants the same ACE the installer would.
& icacls.exe $i5Elsewhere /grant ('*' + $LocalServiceSid + ':(OI)(CI)(RX)') | Out-Null
$i5DllName = 'LibreSpatialApo-1.2.3.4.dll'
$i5ElsewhereDll = Join-Path $i5Elsewhere $i5DllName
[System.IO.File]::WriteAllText($i5ElsewhereDll, 'offline stub')
$i5RecordText = Format-OriginalRecord -SlotName 'MFX' -Displaced '{2222}' -BackupPath 'C:\ProgramData\LibreSpatial\backup\i5\1' -DllName $i5DllName -FxKey 'HKLM:\X\FxProperties'
$i5Records = New-Object 'System.Collections.Specialized.OrderedDictionary'
$i5Records[$repointKey] = $i5RecordText
function Get-OriginalRecords { return $i5Records }
$ProductKey = $i5Key
$ApoDir = $i5ApoDir
$i5Sub = $i5Key.Substring(5).TrimStart('\')
$i5Handle = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($i5Sub, $true)
$i5Handle.SetValue('ApoDllPath', $i5ElsewhereDll, [Microsoft.Win32.RegistryValueKind]::String)
$i5Handle.Close()
$i5Error = ''
try { Invoke-Verify -ClsidArg $repointClsid } catch { $i5Error = $_.Exception.Message }
Expect 'verify looks where the repoint registered the dll (review I5)' $i5Error ''
[void](Remove-Value -Path $i5Key -Name 'ApoDllPath')
$i5FallbackError = ''
try { Invoke-Verify -ClsidArg $repointClsid } catch { $i5FallbackError = $_.Exception.Message }
Expect 'verify still looks in the install directory without a record' ($i5FallbackError -like '*registered DLL is missing*') 'True'
$i5MissingPath = Join-Path $i5Elsewhere 'nested\LibreSpatialApo-1.2.3.4.dll'
$i5Handle = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($i5Sub, $true)
$i5Handle.SetValue('ApoDllPath', $i5MissingPath, [Microsoft.Win32.RegistryValueKind]::String)
$i5Handle.Close()
$i5MissingError = ''
try { Invoke-Verify -ClsidArg $repointClsid } catch { $i5MissingError = $_.Exception.Message }
Expect 'verify reports a recorded dll path that is missing' ($i5MissingError -like '*nested*') 'True'
$ProductKey = $i5SavedKey
$ApoDir = $i5SavedApo

# 13c verify has to prove that audiodg can open the registered DLL, not only that it exists.
# Live rows 444-446: the engine silently skipped a module the service could not read, and a
# folder narrowed to SYSTEM and Administrators is exactly what a failed apply leaves behind.
$i7Folder = Join-Path $sandboxRoot 'verify-service-read'
[void][System.IO.Directory]::CreateDirectory($i7Folder)
$i7Dll = Join-Path $i7Folder $i5DllName
[System.IO.File]::WriteAllText($i7Dll, 'offline stub')
$i7UserSid = [System.Security.Principal.WindowsIdentity]::GetCurrent().User.Value
& icacls.exe $i7Folder /inheritance:r | Out-Null
& icacls.exe $i7Folder /grant:r ('*S-1-5-18:(OI)(CI)F') ('*S-1-5-32-544:(OI)(CI)F') ('*' + $i7UserSid + ':(OI)(CI)F') | Out-Null
$i7Denied = Get-ServiceFolderRead -Path $i7Folder
Expect 'a folder only SYSTEM and administrators may read is not readable for LOCAL SERVICE' ([bool]$i7Denied.Ok) 'False'
& icacls.exe $i7Folder /grant ('*' + $LocalServiceSid + ':(OI)(CI)(RX)') | Out-Null
$i7Allowed = Get-ServiceFolderRead -Path $i7Folder
Expect 'the installer grant gives the folder a read entry for LOCAL SERVICE' ([bool]$i7Allowed.Ok) 'True'
# A deny entry for the service beats any allow entry, and a DLL that stopped inheriting the
# folder's grant is unreadable even when the folder is: verify has to look at both.
& icacls.exe $i7Folder /deny ('*' + $LocalServiceSid + ':(OI)(CI)(RX)') | Out-Null
$i7DenyCheck = Get-ServiceFolderRead -Path $i7Folder
Expect 'a deny entry for LOCAL SERVICE overrides its read grant' ([bool]$i7DenyCheck.Ok) 'False'
& icacls.exe $i7Folder /remove:d ('*' + $LocalServiceSid) | Out-Null
& icacls.exe $i7Dll /inheritance:r | Out-Null
& icacls.exe $i7Dll /grant:r ('*S-1-5-18:F') ('*' + $i7UserSid + ':F') | Out-Null
$i7FileCheck = Get-ServiceFolderRead -Path $i7Dll
Expect 'a dll that does not inherit the folder grant is not readable for LOCAL SERVICE' ([bool]$i7FileCheck.Ok) 'False'
& icacls.exe $i7Dll /reset | Out-Null
$i7FileAllowed = Get-ServiceFolderRead -Path $i7Dll
Expect 'a dll that inherits the folder grant is readable for LOCAL SERVICE' ([bool]$i7FileAllowed.Ok) 'True'
$i7SavedKey = $ProductKey
$i7RecordText = Format-OriginalRecord -SlotName 'MFX' -Displaced '{2222}' -BackupPath 'C:\ProgramData\LibreSpatial\backup\i7\1' -DllName $i5DllName -FxKey 'HKLM:\X\FxProperties'
$i7Records = New-Object 'System.Collections.Specialized.OrderedDictionary'
$i7Records[$repointKey] = $i7RecordText
function Get-OriginalRecords { return $i7Records }
$ProductKey = $i5Key
$i7Sub = $i5Key.Substring(5).TrimStart('\')
$i7Handle = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($i7Sub, $true)
$i7Handle.SetValue('ApoDllPath', $i7Dll, [Microsoft.Win32.RegistryValueKind]::String)
$i7Handle.Close()
# the folder is readable now, so the verify has to pass
$i7VerifyError = ''
try { Invoke-Verify -ClsidArg $repointClsid } catch { $i7VerifyError = $_.Exception.Message }
Expect 'verify passes when the service can read the registered dll' $i7VerifyError ''
# and with the grant taken away again it has to fail, naming the service
& icacls.exe $i7Folder /remove:g ('*' + $LocalServiceSid) | Out-Null
$i7VerifyDenied = ''
try { Invoke-Verify -ClsidArg $repointClsid } catch { $i7VerifyDenied = $_.Exception.Message }
Expect 'verify fails when the service cannot read the registered dll' ($i7VerifyDenied -like '*local service cannot read*') 'True'
$ProductKey = $i7SavedKey
Remove-Item -LiteralPath $i5Key -Recurse -Force -ErrorAction SilentlyContinue


$i6PriorDllName = 'LibreSpatialApo-1.0.0.0.dll'
$i6PriorDllPath = 'C:\Program Files\LibreSpatial\apo\LibreSpatialApo-1.0.0.0.dll'
$i6PriorRecordText = Format-OriginalRecord -SlotName 'MFX' -Displaced '{2222}' -BackupPath 'C:\ProgramData\LibreSpatial\backup\i5\1' -DllName $i6PriorDllName -FxKey 'HKLM:\X\FxProperties'
$i6Records = New-Object 'System.Collections.Specialized.OrderedDictionary'
$i6Records[$repointKey] = $i6PriorRecordText
function Get-OriginalRecords { return $i6Records }
$script:i6Unregistered = New-Object System.Collections.ArrayList
$script:i6Values = New-Object 'System.Collections.Specialized.OrderedDictionary'
$script:i6Values['ApoDllName'] = $i6PriorDllName
$script:i6Values['ApoDllPath'] = $i6PriorDllPath
function Get-RegValue { param([string]$Path, [string]$Name) if ($script:i6Values.Contains($Name)) { return $script:i6Values[$Name] } return $null }
function Remove-Value { param([string]$Path, [string]$Name) [void]$script:i6Values.Remove($Name); return $true }
function Unregister-ApoDll { param([string]$InstallDir, [string]$DllName) [void]$script:i6Unregistered.Add([string]$DllName); return 'unregistered' }
function Invoke-Verify { param([string]$ClsidArg) throw 'verify failed: forced' }
$i6WritesStart = $script:repointWrites.Count
$i6Code = Invoke-Repoint -DllPathArg $repointDll -ClsidArg $repointClsid -ApplyArg -IsAdminArg $true
Expect 'a failed repoint fails (review I6)' $i6Code 1
Expect 'a failed repoint unregisters the new dll' ($script:i6Unregistered.Count) 1
Expect 'a failed repoint unregisters the repointed dll' ([string]$script:i6Unregistered[0]) 'LibreSpatialApo-1.2.3.4.dll'
$i6NewWrites = @($script:repointWrites | Select-Object -Skip $i6WritesStart)
$i6Text = $i6NewWrites -join ';'
Expect 'a failed repoint restores the previous dll name' ($i6Text.Contains('ApoDllName=' + $i6PriorDllName)) 'True'
Expect 'a failed repoint restores the previous dll path' ($i6Text.Contains('ApoDllPath=' + $i6PriorDllPath)) 'True'
$i6RecordWrites = @($i6NewWrites | Where-Object { ([string]$_).StartsWith('OriginalAPO\') })
$i6Restored = [string]$i6RecordWrites[$i6RecordWrites.Count - 1]
Expect 'a failed repoint restores the previous record' ($i6Restored.Substring($i6Restored.IndexOf('=') + 1)) $i6PriorRecordText

# 13c the upgrade schedule matches its comment and the installer document (review I7)
$productWxsPath = Join-Path (Split-Path -Path $Script -Parent) 'wix\Product.wxs'
$productWxsText = [System.IO.File]::ReadAllText($productWxsPath)
Expect 'the major upgrade runs at InstallInitialize (review I7)' ($productWxsText.Contains('Schedule="afterInstallInitialize"')) 'True'
$upgradeIndex = $productWxsText.IndexOf('<MajorUpgrade')
$upgradeLead = ''
if ($upgradeIndex -gt 400) { $upgradeLead = $productWxsText.Substring($upgradeIndex - 400, 400) } elseif ($upgradeIndex -ge 0) { $upgradeLead = $productWxsText.Substring(0, $upgradeIndex) }
Expect 'the major upgrade comment names its schedule' ($upgradeLead.Contains('afterInstallInitialize')) 'True'
Expect 'the major upgrade comment no longer claims late removal' ($upgradeLead.Contains('after the new one is in place')) 'False'
$installDocText = [System.IO.File]::ReadAllText((Join-Path (Split-Path -Path $Script -Parent) '..\docs\INSTALL.md'))
Expect 'the install document names the upgrade schedule' ($installDocText.Contains('afterInstallInitialize')) 'True'

# 14 unregister deletes our own key last and a refused delete still restarts
$repointForeignError = ''
try { [void](Remove-ProductKey -Path 'HKLM:\SOFTWARE\SomethingElse') } catch { $repointForeignError = $_.Exception.Message }
Expect 'the key deletion refuses a foreign key' ($repointForeignError -like '*not ours*') 'True'

$script:unregisterOrder = New-Object System.Collections.ArrayList
$script:keyOutcome = 'deleted'
function Get-OriginalRecords {
    $d = New-Object 'System.Collections.Specialized.OrderedDictionary'
    $d[$repointKey] = $repointRecord
    return $d
}
function Unregister-ApoDll { param([string]$InstallDir, [string]$DllName) return 'removed' }
function Remove-AttributedClsid { param([string]$ClsidArg) [void]$script:unregisterOrder.Add('clsid'); return 'removed' }
function Get-RegValue { param([string]$Path, [string]$Name) return $null }
function Restore-Guard { param([string]$Recorded) [void]$script:unregisterOrder.Add('guard') }
function Remove-Value { param([string]$Path, [string]$Name) [void]$script:unregisterOrder.Add('value'); return $true }
function Remove-ProductKey { param([string]$Path) [void]$script:unregisterOrder.Add('key'); return $script:keyOutcome }
function Restart-AudioService { param([switch]$NoRestart) [void]$script:unregisterOrder.Add('restart') }

$unregisterCode = Invoke-Unregister -ClsidArg $repointClsid -ApplyArg
Expect 'a completed unregister returns success' $unregisterCode 0
Expect 'the key deletion is the last write' ([string]$script:unregisterOrder[$script:unregisterOrder.Count - 2]) 'key'
Expect 'the restart is the last step' ([string]$script:unregisterOrder[$script:unregisterOrder.Count - 1]) 'restart'

$script:unregisterOrder.Clear()
$script:keyOutcome = 'denied'
$deniedCode = Invoke-Unregister -ClsidArg $repointClsid -ApplyArg
Expect 'a denied key deletion still returns success' $deniedCode 0
Expect 'a denied key deletion still attempts the delete' ($script:unregisterOrder.Contains('key')) 'True'
Expect 'a denied key deletion still restarts' ($script:unregisterOrder.Contains('restart')) 'True'

# 15 the audio restart waits for the service to stop and reports a failed start (review I9)
$i9Log = New-Object System.Collections.ArrayList
$i9States = New-Object System.Collections.ArrayList
$i9StartExit = 0
$i9AlwaysRunning = $false
function Invoke-Sc { param([string[]]$Arguments) [void]$i9Log.Add([string]$Arguments[0]); if ($Arguments[0] -eq 'start') { return $i9StartExit }; return 0 }
function Get-AudioServiceState { [void]$i9Log.Add('query'); if ($i9AlwaysRunning) { return 'RUNNING' }; if ($i9States.Count -gt 0) { $next = [string]$i9States[0]; $i9States.RemoveAt(0); return $next }; return 'STOPPED' }
function Start-Sleep { param([int]$Milliseconds) }
$i9RestartNode = @($ast.FindAll({ param($node) $node -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq 'Restart-AudioService' }, $true))
Expect 'the installer defines the restart step' ($i9RestartNode.Count) 1
if ($i9RestartNode.Count -eq 1) { Invoke-Expression $i9RestartNode[0].Extent.Text }

$i9States.Add('STOP_PENDING')
$i9States.Add('STOPPED')
$i9Ran = $true
try { Restart-AudioService } catch { $i9Ran = $false }
Expect 'the restart completes' $i9Ran 'True'
Expect 'the restart stops, waits until the service is STOPPED, then starts' (($i9Log -join ',') -eq 'stop,query,query,start') 'True'

$i9States.Clear()
$i9AlwaysRunning = $true
$i9WaitError = ''
try { [void](Wait-AudioServiceStopped -TimeoutSeconds 1) } catch { $i9WaitError = $_.Exception.Message }
$i9AlwaysRunning = $false
Expect 'a service that never stops is an error' ($i9WaitError -like '*did not stop*') 'True'

$i9Log.Clear()
$i9States.Clear()
$i9StartExit = 5
$i9StartError = ''
try { Restart-AudioService } catch { $i9StartError = $_.Exception.Message }
Expect 'a failed start is an error' ($i9StartError -like '*failed to start*') 'True'
$i9StartExit = 0

# 16 the package ships the updater and refuses to build without every output (review U1)
$u1Required = @(
    @{ Id = 'UpdaterExe'; Component = 'CmpUpdaterExe'; Source = 'app\LibreSpatial.Updater.Cli\bin\Release\net10.0\osupdate.exe' },
    @{ Id = 'UpdaterExeDll'; Component = 'CmpUpdaterExeDll'; Source = 'app\LibreSpatial.Updater.Cli\bin\Release\net10.0\osupdate.dll' },
    @{ Id = 'UpdaterDeps'; Component = 'CmpUpdaterDeps'; Source = 'app\LibreSpatial.Updater.Cli\bin\Release\net10.0\osupdate.deps.json' },
    @{ Id = 'UpdaterRuntimeConfig'; Component = 'CmpUpdaterRuntimeConfig'; Source = 'app\LibreSpatial.Updater.Cli\bin\Release\net10.0\osupdate.runtimeconfig.json' },
    @{ Id = 'UpdaterLib'; Component = 'CmpUpdaterLib'; Source = 'app\LibreSpatial.Updater\bin\Release\net10.0\LibreSpatial.Updater.dll' }
)
foreach ($u1Entry in $u1Required) {
    Expect ('the msi ships ' + $u1Entry.Id) (($productWxsText.Contains('Id="' + $u1Entry.Id + '"')) -and ($productWxsText.Contains('Source="' + $u1Entry.Source + '"'))) 'True'
    Expect ('the feature installs ' + $u1Entry.Component) ($productWxsText.Contains('<ComponentRef Id="' + $u1Entry.Component + '" />')) 'True'
}
$u1BuildText = [System.IO.File]::ReadAllText((Join-Path (Split-Path -Path $Script -Parent) '..\installer\wix\build.ps1'))
foreach ($u1Path in @('app\LibreSpatial.Tray\bin\Release\net10.0-windows\LibreSpatialTray.dll', 'app\LibreSpatial.Updater.Cli\bin\Release\net10.0\osupdate.exe', 'app\LibreSpatial.Updater.Cli\bin\Release\net10.0\osupdate.dll', 'app\LibreSpatial.Updater.Cli\bin\Release\net10.0\osupdate.deps.json', 'app\LibreSpatial.Updater.Cli\bin\Release\net10.0\osupdate.runtimeconfig.json', 'app\LibreSpatial.Updater\bin\Release\net10.0\LibreSpatial.Updater.dll')) {
    Expect ('build.ps1 requires ' + (Split-Path -Leaf $u1Path)) ($u1BuildText.Contains($u1Path)) 'True'
}

# 17 apply records the endpoint guid the package reads back on an upgrade (review U2)
$u2SetNode = @($ast.FindAll({ param($node) $node -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq 'Set-StringValue' }, $true))
if ($u2SetNode.Count -eq 1) { Invoke-Expression $u2SetNode[0].Extent.Text }
$u2KeyPath = 'HKCU:\Software\LibreSpatialTest-' + [guid]::NewGuid().ToString('N')
[void](New-Item -Path $u2KeyPath -Force)
$u2Journal = New-Object System.Collections.ArrayList
$u2Error = ''
try { Write-EndpointValue -Path $u2KeyPath -Name 'EndpointGuid' -Value '{deadbeef-0000-0000-0000-000000000000}' -Journal $u2Journal } catch { $u2Error = $_.Exception.Message }
$u2Stored = (Get-ItemProperty -Path $u2KeyPath -Name 'EndpointGuid' -ErrorAction SilentlyContinue).EndpointGuid
Expect 'apply records the endpoint guid' (($u2Error -eq '') -and ([string]$u2Stored -eq '{deadbeef-0000-0000-0000-000000000000}') -and ($u2Journal.Count -eq 1)) 'True'
$u2PropertyIndex = $productWxsText.IndexOf('<Property Id="TARGET_ENDPOINT"')
$u2KeyIndex = $productWxsText.IndexOf('Key="SOFTWARE\LibreSpatial"', [Math]::Max($u2PropertyIndex, 0))
$u2NameIndex = $productWxsText.IndexOf('Name="EndpointGuid"', [Math]::Max($u2PropertyIndex, 0))
Expect 'the package reads the endpoint guid from the install record' (($u2PropertyIndex -ge 0) -and ($u2KeyIndex -gt $u2PropertyIndex) -and ($u2NameIndex -gt $u2KeyIndex)) 'True'
$u2LaunchIndex = $productWxsText.IndexOf('Condition="TARGET_ENDPOINT OR Installed OR REMOVE"')
$u2MessageEnd = $productWxsText.IndexOf('/>', [Math]::Max($u2LaunchIndex, 0))
$u2MessageText = ''
if (($u2LaunchIndex -ge 0) -and ($u2MessageEnd -gt $u2LaunchIndex)) { $u2MessageText = $productWxsText.Substring($u2LaunchIndex, $u2MessageEnd - $u2LaunchIndex) }
Expect 'the launch message names the install record' ($u2MessageText.Contains('the install record')) 'True'
Expect 'apply writes the endpoint guid through the helper' ((Get-Command Invoke-Apply).Definition.Contains('Write-EndpointValue')) 'True'
Remove-Item -Path $u2KeyPath -Recurse -Force -ErrorAction SilentlyContinue

# 18 the package compiles from this tree and a failed apply puts the guard back (review WP10)
# The WiX compiler rejects a RegistrySearch without a type and a generated component that holds
# more than one file. Both of those passed this check while it only read the text.
$u3SearchMatch = [regex]::Match($productWxsText, '<RegistrySearch[^>]*Id="TargetEndpointReg"[^>]*/>')
Expect 'the endpoint registry search declares its type' ($u3SearchMatch.Success -and $u3SearchMatch.Value.Contains('Type="raw"')) 'True'
$u3Blocks = [regex]::Matches($productWxsText, '(?s)<Component\b[^>]*Guid="\*"[^>]*>.*?</Component>')
$u3Multi = 0
foreach ($u3Block in $u3Blocks) {
    if (([regex]::Matches($u3Block.Value, '<File\b')).Count -gt 1) { $u3Multi++ }
}
Expect 'no generated component holds more than one file' $u3Multi 0
foreach ($u3Name in @('Get-RegValue', 'Set-DwordValue', 'Set-StringValue', 'Remove-Value', 'Restore-Guard', 'Remove-ProductKey', 'Undo-Journal')) {
    $u3Node = @($ast.FindAll({ param($node) $node -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq $u3Name }, $true))
    if ($u3Node.Count -eq 1) { Invoke-Expression $u3Node[0].Extent.Text }
}
# Only the guard branch is under test here; the product key lives in HKLM in real use.
function Remove-ProductKey { param([string]$Path) return 'test' }
$u3Guard = 'HKCU:\Software\LibreSpatialTest-' + [guid]::NewGuid().ToString('N')
$u3Product = 'HKCU:\Software\LibreSpatialTest-' + [guid]::NewGuid().ToString('N')
[void](New-Item -Path $u3Guard -Force)
[void](New-Item -Path $u3Product -Force)
$u3SavedGuard = $GuardKey
$u3SavedProduct = $ProductKey
$GuardKey = $u3Guard
$ProductKey = $u3Product
$u3Error = ''
$u3Kind = 'missing'
$u3Value = -1
$u3AbsentError = ''
$u3Absent = 'kept'
try {
    [void](Set-DwordValue -Path $u3Guard -Name $GuardValue -Value 2)
    $u3Journal = New-Object System.Collections.ArrayList
    [void]$u3Journal.Add(@{ Kind = 'guard'; Path = $u3Guard; Name = $GuardValue; Value = '1' })
    Undo-Journal -Journal $u3Journal
    $u3Kind = (Get-Item -LiteralPath $u3Guard).GetValueKind($GuardValue).ToString()
    $u3Value = [int](Get-RegValue -Path $u3Guard -Name $GuardValue)
} catch { $u3Error = $_.Exception.Message }
Expect 'a rolled-back apply restores the guard as a DWORD' ($u3Error + '|' + $u3Kind + '|' + $u3Value) '|DWord|1'
try {
    [void](Set-DwordValue -Path $u3Guard -Name $GuardValue -Value 1)
    $u3AbsentJournal = New-Object System.Collections.ArrayList
    [void]$u3AbsentJournal.Add(@{ Kind = 'guard'; Path = $u3Guard; Name = $GuardValue; Value = $GuardAbsent })
    Undo-Journal -Journal $u3AbsentJournal
    if ($null -eq (Get-RegValue -Path $u3Guard -Name $GuardValue)) { $u3Absent = 'gone' }
} catch { $u3AbsentError = $_.Exception.Message }
Expect 'a rolled-back apply deletes a guard that was absent' ($u3AbsentError + '|' + $u3Absent) '|gone'
$GuardKey = $u3SavedGuard
$ProductKey = $u3SavedProduct
Remove-Item -LiteralPath $u3Guard -Recurse -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath $u3Product -Recurse -Force -ErrorAction SilentlyContinue

# PowerShell 7 module path inherited by Windows PowerShell 5.1: started from a PowerShell 7
# window, 5.1 loads the 7.x security module and its first Get-Acl fails with
# "member ... is already present" (STATUS rows 236-240).
$ps7Sample = 'C:\Users\u\Documents\PowerShell\Modules;C:\Program Files\PowerShell\Modules;c:\program files\powershell\7\Modules;C:\Users\u\Documents\WindowsPowerShell\Modules;C:\Program Files\WindowsPowerShell\Modules;C:\WINDOWS\system32\WindowsPowerShell\v1.0\Modules;D:\Tools\Modules'
$ps7Filtered = ''
if (Get-Command -Name Get-DesktopModulePath -ErrorAction SilentlyContinue) { $ps7Filtered = Get-DesktopModulePath -PathText $ps7Sample }
Expect 'module path drops the PowerShell 7 entries and keeps the rest in order' $ps7Filtered 'C:\Users\u\Documents\WindowsPowerShell\Modules;C:\Program Files\WindowsPowerShell\Modules;C:\WINDOWS\system32\WindowsPowerShell\v1.0\Modules;D:\Tools\Modules'
$ps7Empty = 'unset'
if (Get-Command -Name Get-DesktopModulePath -ErrorAction SilentlyContinue) { $ps7Empty = Get-DesktopModulePath -PathText '' }
Expect 'an empty module path stays empty' $ps7Empty ''

# the script body repairs the path before the action switch runs
function Test-OutsideFunction {
    param($Node)
    for ($p = $Node.Parent; $null -ne $p; $p = $p.Parent) {
        if ($p -is [System.Management.Automation.Language.FunctionDefinitionAst]) { return $false }
    }
    return $true
}
$switchNode = $ast.Find({ param($node) ($node -is [System.Management.Automation.Language.SwitchStatementAst]) -and ($node.Condition.Extent.Text -eq '$Action') -and (Test-OutsideFunction $node) }, $true)
$repairCall = $ast.Find({ param($node) ($node -is [System.Management.Automation.Language.CommandAst]) -and ($node.GetCommandName() -eq 'Repair-DesktopModulePath') -and (Test-OutsideFunction $node) }, $true)
$repairBeforeSwitch = ($null -ne $repairCall) -and ($null -ne $switchNode) -and ($repairCall.Extent.StartOffset -lt $switchNode.Extent.StartOffset)
Expect 'the installer repairs the module path before any action' $repairBeforeSwitch 'True'

# behaviour in a real Windows PowerShell 5.1 child with a PowerShell 7 style stand-in module
$ps7Modules = Join-Path $sandboxRoot 'PowerShell\7\Modules'
$standIn = Join-Path $ps7Modules 'Microsoft.PowerShell.Security'
[void][System.IO.Directory]::CreateDirectory($standIn)
$securityManifest = Join-Path $PSHOME 'Modules\Microsoft.PowerShell.Security\Microsoft.PowerShell.Security.psd1'
$standInManifest = ([System.IO.File]::ReadAllText($securityManifest)) -replace 'ModuleVersion\s*=\s*"[^"]*"', 'ModuleVersion="7.0.0.0"'
$standInManifest = $standInManifest.TrimEnd().TrimEnd('}') + "TypesToProcess=`"Security.types.ps1xml`"`r`n}`r`n"
[System.IO.File]::WriteAllText((Join-Path $standIn 'Microsoft.PowerShell.Security.psd1'), $standInManifest)
$standInTypes = '<?xml version="1.0" encoding="utf-8" ?><Types><Type><Name>System.Security.AccessControl.ObjectSecurity</Name><Members><ScriptProperty><Name>Owner</Name><GetScriptBlock>''stand-in''</GetScriptBlock></ScriptProperty></Members></Type></Types>'
[System.IO.File]::WriteAllText((Join-Path $standIn 'Security.types.ps1xml'), $standInTypes)
$childScript = Join-Path $sandboxRoot 'ps7-child.ps1'
$childText = @'
param([string]$Installer, [string]$Mode)
$ast = [System.Management.Automation.Language.Parser]::ParseFile($Installer, [ref]$null, [ref]$null)
foreach ($node in $ast.FindAll({ param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] }, $true)) { Invoke-Expression $node.Extent.Text }
if ($Mode -eq 'repaired') { Repair-DesktopModulePath }
try { [void](Get-Acl -LiteralPath $env:SystemRoot -ErrorAction Stop); 'acl ok' } catch {
    $aclMessage = $_.Exception.Message
    $why = ''
    try { Import-Module Microsoft.PowerShell.Security -ErrorAction Stop } catch { $why = $_.Exception.Message }
    'acl failed: ' + $aclMessage + ' | ' + $why
}
'@
[System.IO.File]::WriteAllText($childScript, $childText)
$systemPowerShell = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
$savedModulePath = $env:PSModulePath
$env:PSModulePath = $ps7Modules + ';' + [Environment]::GetEnvironmentVariable('PSModulePath', 'Machine')
$controlOutput = (& $systemPowerShell -NoProfile -ExecutionPolicy Bypass -File $childScript -Installer $Script -Mode control | Out-String).Trim()
$repairedOutput = (& $systemPowerShell -NoProfile -ExecutionPolicy Bypass -File $childScript -Installer $Script -Mode repaired | Out-String).Trim()
$env:PSModulePath = $savedModulePath
Expect 'the stand-in breaks Get-Acl without the repair (control)' ($controlOutput -like 'acl failed:*already present*') 'True'
Expect 'Get-Acl works after the repair with a PowerShell 7 module path' $repairedOutput 'acl ok'

# 13 slot value type: PKEY_FX_StreamEffectClsid (,5 ,6 ,7) holds one CLSID, and only the
# composite keys (,13 ,14 ,15) are multi-strings; our APO chains the displaced effect itself, so
# the slot holds our CLSID alone, as REG_SZ. Restore and undo return the value's original type,
# and remove a slot value that was absent before (WP7 live run 2026-12-04).
$typeRoot = 'HKCU:\Software\LibreSpatialTest-' + [guid]::NewGuid().ToString('N')
$typeFxKey = Join-Path $typeRoot 'FxProperties'
New-Item -Path $typeFxKey -Force | Out-Null
$sfxName = Get-SlotValueName -SlotName 'SFX'
$ours = '{7F3C1A52-9B21-4A11-8E5E-2C44911D6AE0}'
$theirs = '{11111111-2222-3333-4444-555555555555}'
New-ItemProperty -Path $typeFxKey -Name $sfxName -PropertyType String -Value $theirs -Force | Out-Null
$typeError = ''
$kindBefore = ''
try {
    $kindBefore = Get-SlotValueKind -FxKey $typeFxKey -Name $sfxName
    Write-SlotValue -FxKey $typeFxKey -Name $sfxName -Clsid $ours
} catch { $typeError = $_.Exception.Message }
Expect 'slot type helpers exist and run' $typeError ''
Expect 'the kind of a REG_SZ slot is read before the write' $kindBefore 'String'
$typeRaw = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($typeFxKey.Substring(6))
$kindAfter = ''
$valueAfter = ''
if ($null -ne $typeRaw) {
    if ($null -ne $typeRaw.GetValue($sfxName)) { $kindAfter = [string]$typeRaw.GetValueKind($sfxName); $valueAfter = [string]$typeRaw.GetValue($sfxName) }
    $typeRaw.Close()
}
Expect 'apply writes the SFX slot as REG_SZ' $kindAfter 'String'
Expect 'apply writes our CLSID alone, not a list with the displaced one' $valueAfter $ours
$applyText = (Get-Command Invoke-Apply).Definition
Expect 'apply never writes the displaced CLSID into the slot' ($applyText.Contains('$newValues + $displaced')) 'False'
Expect 'apply writes the slot through Write-SlotValue' ($applyText.Contains('Write-SlotValue -FxKey $fxKey -Name $valueName -Clsid $ClsidArg')) 'True'
Expect 'apply journals the original kind' ($applyText.Contains("Kind = 'slot'; Path = `$fxKey; Name = `$valueName; Values = `$originalValues; ValueKind = `$originalKind")) 'True'
$restoreError = ''
try { Restore-SlotValue -FxKey $typeFxKey -Name $sfxName -Values @($theirs) -ValueKind 'String' } catch { $restoreError = $_.Exception.Message }
Expect 'restore of a REG_SZ slot runs' $restoreError ''
$typeRaw = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($typeFxKey.Substring(6))
$kindRestored = ''
$valueRestored = ''
if ($null -ne $typeRaw) {
    if ($null -ne $typeRaw.GetValue($sfxName)) { $kindRestored = [string]$typeRaw.GetValueKind($sfxName); $valueRestored = [string]$typeRaw.GetValue($sfxName) }
    $typeRaw.Close()
}
Expect 'restore returns the REG_SZ type' $kindRestored 'String'
Expect 'restore returns the displaced CLSID' $valueRestored $theirs
$absentError = ''
$kindAbsent = ''
try {
    Restore-SlotValue -FxKey $typeFxKey -Name $sfxName -Values @() -ValueKind 'Absent'
    $kindAbsent = Get-SlotValueKind -FxKey $typeFxKey -Name $sfxName
} catch { $absentError = $_.Exception.Message }
Expect 'restore of a slot that was absent runs' $absentError ''
Expect 'a slot that was absent before is absent after' $kindAbsent 'Absent'
Remove-Item -Path $typeRoot -Recurse -Force -ErrorAction SilentlyContinue
$undoText = (Get-Command Undo-Journal).Definition
Expect 'undo returns the slot through Restore-SlotValue' ($undoText.Contains('Restore-SlotValue -FxKey $step.Path -Name $step.Name -Values $step.Values -ValueKind $step.ValueKind')) 'True'
$restoreText = (Get-Command Invoke-RestoreOne).Definition
Expect 'restore from the export removes a slot the export does not hold' ($restoreText.Contains("Restore-SlotValue -FxKey `$parsed.fxKey -Name (Get-SlotValueName -SlotName `$slotName) -Values @() -ValueKind 'Absent'")) 'True'
Expect 'restore rethrows an unregister failure while the CLSID is still registered' ($restoreText.Contains("if (Test-Path -LiteralPath ('Registry::HKEY_CLASSES_ROOT\CLSID\' + `$Clsid)) { throw }")) 'True'
# the same path form must find a CLSID that is always registered (the system's own COM class)
Expect 'the CLSID path form resolves a registered class' (Test-Path -LiteralPath ('Registry::HKEY_CLASSES_ROOT\CLSID\' + '{00000303-0000-0000-C000-000000000046}')) 'True'

# 10 the install has to let LOCAL SERVICE read the apo folder, and both rollback paths have to put
# the previous ACL back byte for byte: audiodg runs as LOCAL SERVICE and cannot load a DLL it may
# not read (offline review of the live crash, 2026-12-04).
$z1ApplyText = (Get-Command Invoke-Apply).Definition
Expect 'apply journals the apo folder ACL before it changes it' ($z1ApplyText.Contains("Kind = 'acl'")) 'True'
Expect 'apply grants the apo folder to LOCAL SERVICE by SID' ($z1ApplyText.Contains('Grant-ServiceFolderRead -Path $ApoDir')) 'True'
$z1GrantText = (Get-Command Grant-ServiceFolderRead).Definition
Expect 'the apo grant names LOCAL SERVICE by SID' ($z1GrantText.Contains('$LocalServiceSid')) 'True'
Expect 'the apo grant is read and execute, inherited by files and folders' (($z1GrantText.Contains("'ReadAndExecute'")) -and ($z1GrantText.Contains("'ContainerInherit,ObjectInherit'"))) 'True'
$z1UndoText = (Get-Command Undo-Journal).Definition
Expect 'a rolled-back apply puts the apo ACL back' (($z1UndoText.Contains("'acl'")) -and ($z1UndoText.Contains('Restore-AclRecord'))) 'True'
$z1RestoreText = (Get-Command Invoke-RestoreOne).Definition
Expect 'restore puts the recorded apo ACL back' ($z1RestoreText.Contains('apo-acl.sddl')) 'True'
Expect 'rollback says when a journal has no child record (older backup)' ($z1UndoText.Contains('older backup')) 'True'
Expect 'restore says when a backup has no child record (older backup)' ($z1RestoreText.Contains('older backup')) 'True'
# The registry provider's New-Item under HKLM\SOFTWARE is refused on the owner's machine even
# elevated ("Requested registry access is not allowed", live 2026-12-04), while the registry
# API's CreateSubKey works there; Apply has to create the product key through the API.
Expect 'apply creates the product key through the registry API' ($z1ApplyText.Contains('CreateSubKey($ProductSubKey)')) 'True'
Expect 'apply does not create the product key with the registry provider' ($z1ApplyText.Contains('New-Item -Path $ProductKey')) 'False'
$z1StateText = (Get-Command Save-Backup).Definition
Expect 'the backup records whether the product key existed' ($z1StateText.Contains('productKeyPresent')) 'True'
Expect 'apply journals the product key before it creates it' ($z1ApplyText.Contains("Kind = 'productkey'")) 'True'
Expect 'rollback deletes the product key only when the install created it' (($z1UndoText.Contains("'productkey'")) -and ($z1UndoText.Contains('Remove-ProductKey'))) 'True'
$z1RestoreAllText = (Get-Command Invoke-RestoreAll).Definition
Expect 'restore decides the product key from the recorded state' (($z1RestoreAllText.Contains('productKeyPresent')) -and ($z1RestoreAllText.Contains('Remove-ProductKey'))) 'True'

$z1Dir = Join-Path $sandboxRoot 'apo-acl-probe'
[void][System.IO.Directory]::CreateDirectory($z1Dir)
$z1Before = Get-FolderAclSddl -Path $z1Dir
$z1Err = ''
$z1Granted = 'no'
try {
    Grant-ServiceFolderRead -Path $z1Dir
    $z1Acl = Get-Acl -LiteralPath $z1Dir
    foreach ($z1Rule in $z1Acl.Access) {
        $z1Ref = [string]$z1Rule.IdentityReference.Value
        if ($z1Ref -notmatch '^S-1-') {
            try { $z1Ref = ([System.Security.Principal.NTAccount]$z1Ref).Translate([System.Security.Principal.SecurityIdentifier]).Value } catch { }
        }
        if ($z1Ref -eq $LocalServiceSid) {
            $z1Rights = [string]$z1Rule.FileSystemRights
            $z1Inherit = [string]$z1Rule.InheritanceFlags
            if (($z1Rights.Contains('ReadAndExecute')) -and ($z1Inherit.Contains('ContainerInherit'))) { $z1Granted = 'yes' }
        }
    }
} catch { $z1Err = $_.Exception.Message }
Expect 'the apo grant runs on a folder' $z1Err ''
Expect 'the apo grant is one inheriting LOCAL SERVICE read-and-execute ACE' $z1Granted 'yes'
$z1RestoreErr = ''
try { Set-FolderAclSddl -Path $z1Dir -Sddl $z1Before } catch { $z1RestoreErr = $_.Exception.Message }
Expect 'the apo ACL restore runs' $z1RestoreErr ''
Expect 'the apo ACL restore is byte for byte the recorded SDDL' (Get-FolderAclSddl -Path $z1Dir) $z1Before

# functional: rollback keeps a product key it did not create, and deletes one it did
$z2Calls = New-Object System.Collections.ArrayList
function Remove-ProductKey { param([string]$Path) [void]$z2Calls.Add([string]$Path); return 'deleted' }
$z2Product = 'HKCU:\Software\LibreSpatialTest-' + [guid]::NewGuid().ToString('N')
[void](New-Item -Path $z2Product -Force)
$z2SavedProduct = $ProductKey
$ProductKey = $z2Product
$z2Err = ''
$z2KeepCount = -1
$z2StillThere = 'missing'
$z2DeleteCount = -1
try {
    $z2KeepJournal = New-Object System.Collections.ArrayList
    [void]$z2KeepJournal.Add(@{ Kind = 'productkey'; Value = 'present' })
    Undo-Journal -Journal $z2KeepJournal
    $z2KeepCount = $z2Calls.Count
    $z2StillThere = [string](Test-Path -LiteralPath $z2Product)
    $z2DeleteJournal = New-Object System.Collections.ArrayList
    [void]$z2DeleteJournal.Add(@{ Kind = 'productkey'; Value = 'absent' })
    Undo-Journal -Journal $z2DeleteJournal
    $z2DeleteCount = $z2Calls.Count - $z2KeepCount
} catch { $z2Err = $_.Exception.Message }
$ProductKey = $z2SavedProduct
Expect 'rollback runs on both product key cases' $z2Err ''
Expect 'rollback keeps a product key it did not create' $z2KeepCount 0
Expect 'a product key that existed stays after rollback' $z2StillThere 'True'
Expect 'rollback deletes a product key the install created' $z2DeleteCount 1
Remove-Item -LiteralPath $z2Product -Recurse -Force -ErrorAction SilentlyContinue

# 11 a failed Apply used to come back with the apo folder's auto-inherited flag dropped and an
# orphan LOCAL SERVICE entry left on the DLL it had installed (rows 495, 506). The probe mimics
# the live shape: a folder that inherits from a parent, a file inside it, the installer's own
# grant, then the installer's own rollback path.
$z3Parent = Join-Path $sandboxRoot 'acl-parent'
[void][System.IO.Directory]::CreateDirectory($z3Parent)
$z3ParentAcl = Get-Acl -LiteralPath $z3Parent
# protected parent, with the entries it inherited kept as explicit copies, so children inherit
# (D:AI) and this probe can still write below it without elevation
$z3ParentAcl.SetAccessRuleProtection($true, $true)
Set-Acl -LiteralPath $z3Parent -AclObject $z3ParentAcl
$z3Dir = Join-Path $z3Parent 'apo'
[void][System.IO.Directory]::CreateDirectory($z3Dir)
$z3Child = Join-Path $z3Dir 'LibreSpatialApo-0.0.0.dll'
[void][System.IO.File]::WriteAllText($z3Child, 'probe')
$z3FolderBefore = Get-FolderAclSddl -Path $z3Dir
$z3ChildBefore = (Get-Acl -LiteralPath $z3Child).GetSecurityDescriptorSddlForm([System.Security.AccessControl.AccessControlSections]::All)
$z3Inherited = 'no'
if (($z3FolderBefore.Contains('D:AI')) -or ($z3FolderBefore.Contains('D:PAI'))) { $z3Inherited = 'yes' }
Expect 'the probe folder inherits from its parent (D:AI or D:PAI)' $z3Inherited 'yes'
$z3Err = ''
try { Grant-ServiceFolderRead -Path $z3Dir } catch { $z3Err = $_.Exception.Message }
Expect 'the probe grant runs' $z3Err ''
$z3Journal = New-Object System.Collections.ArrayList
[void]$z3Journal.Add(@{ Kind = 'productkey'; Value = 'present' })
[void]$z3Journal.Add(@{ Kind = 'acl'; Path = $z3Dir; Sddl = $z3FolderBefore })
$z3UndoErr = ''
try { Undo-Journal -Journal $z3Journal } catch { $z3UndoErr = $_.Exception.Message }
Expect 'the probe rollback runs' $z3UndoErr ''
Expect 'rollback gives the apo folder back byte for byte (control flags included)' (Get-FolderAclSddl -Path $z3Dir) $z3FolderBefore
Expect 'rollback gives the apo folder file back byte for byte' ((Get-Acl -LiteralPath $z3Child).GetSecurityDescriptorSddlForm([System.Security.AccessControl.AccessControlSections]::All)) $z3ChildBefore

# the other half of the defect: Apply recorded the folder after Initialize-ProductFolders had
# narrowed it, so rollback put back the narrowed ACL instead of the one that was there before.
# Apply now records before the narrowing, children included, and the probe follows that order.
function Assert-AdminFolderOwner { param([string]$Path, [string]$OwnerSid = '') }
$z4Base = Join-Path $sandboxRoot 'record-order'
[void][System.IO.Directory]::CreateDirectory($z4Base)
$z4BaseAcl = Get-Acl -LiteralPath $z4Base
$z4BaseAcl.SetAccessRuleProtection($true, $true)
Set-Acl -LiteralPath $z4Base -AclObject $z4BaseAcl
$z4Root = Join-Path $z4Base 'product'
[void][System.IO.Directory]::CreateDirectory($z4Root)
$z4Child = Join-Path $z4Root 'marker.txt'
[void][System.IO.File]::WriteAllText($z4Child, 'probe')
$z4Record = Get-AclRecord -Path $z4Root
$z4ChildBefore = (Get-Acl -LiteralPath $z4Child).GetSecurityDescriptorSddlForm([System.Security.AccessControl.AccessControlSections]::All)
Initialize-ProductFolders -Root $z4Root -Backup (Join-Path $z4Base 'backup') -Apo (Join-Path $z4Base 'apo')
$z4Narrowed = Get-FolderAclSddl -Path $z4Root
Expect 'the folder is auto-inherited before the installer narrows it' ($z4Record.Sddl.Contains('D:AI')) 'True'
Expect 'the installer narrows the folder to a protected ACL' ($z4Narrowed.Contains('D:P')) 'True'
Expect 'the record taken before the narrowing keeps the child' ([int]$z4Record.Children.Count) 1
$z4Journal = New-Object System.Collections.ArrayList
[void]$z4Journal.Add(@{ Kind = 'productkey'; Value = 'present' })
[void]$z4Journal.Add(@{ Kind = 'acl'; Path = $z4Root; Sddl = $z4Record.Sddl; Children = $z4Record.Children })
$z4UndoErr = ''
try { Undo-Journal -Journal $z4Journal } catch { $z4UndoErr = $_.Exception.Message }
Expect 'the record-order rollback runs' $z4UndoErr ''
Expect 'rollback returns the folder to the ACL it had before the install' (Get-FolderAclSddl -Path $z4Root) $z4Record.Sddl
Expect 'rollback returns the recorded child to its own ACL' ((Get-Acl -LiteralPath $z4Child).GetSecurityDescriptorSddlForm([System.Security.AccessControl.AccessControlSections]::All)) $z4ChildBefore

# 11c a failed Apply has to leave the product folders byte-exact whatever point it fails at: the
# live run failed twice after the LOCAL SERVICE grant (rows 495, 506). The probe drives the
# installer's own Invoke-Apply on sandboxed folders and an HKCU slot key. Only the pieces that
# would touch the machine are replaced (COM registration through regsvr32, the registry export
# of an HKLM slot key, the product key deletion); the journal, the ACL record and the rollback
# are the shipped code.
$z5Base = Join-Path $sandboxRoot 'apply-failure'
[void][System.IO.Directory]::CreateDirectory($z5Base)
$z5BaseAcl = Get-Acl -LiteralPath $z5Base
$z5BaseAcl.SetAccessRuleProtection($true, $true)
Set-Acl -LiteralPath $z5Base -AclObject $z5BaseAcl
$z5Source = Join-Path $z5Base 'LibreSpatialApo.dll'
[void][System.IO.File]::WriteAllText($z5Source, 'probe payload')
$z5ExpectedDll = Get-InstalledDllName -Source $z5Source
$z5Saved = @{ ProgramDataRoot = $ProgramDataRoot; ApoDir = $ApoDir; BackupRootDefault = $BackupRootDefault; ConfigDir = $ConfigDir; ConfigPath = $ConfigPath; LogDir = $LogDir; ProductKey = $ProductKey; ProductKeyName = $ProductKeyName; ProductSubKey = $ProductSubKey }
$script:z5FxKey = ''
$script:z5Guid = ''
$script:z5SlotCalls = 0
$script:z6LockPath = ''
$script:z6Handle = $null
function Register-InstalledDll { param([string]$Path) return $Path }
function Unregister-ApoDll { param([string]$InstallDir, [string]$DllName) return 'unregistered' }
function Save-Backup {
    param([string]$Root, [string]$DeviceKey, [string]$FxKey, [string]$SlotName, $SlotValues, [bool]$ModePresent = $true, [bool]$ProductKeyPresent = $true)
    $path = New-BackupPath -Root $Root -DeviceKey $DeviceKey
    [void][System.IO.Directory]::CreateDirectory($path)
    return $path
}
# The real preparation protects the folders and hands them to SYSTEM and Administrators alone.
# Writing that back needs a privilege an unelevated probe does not hold (measured: a protected
# DACL makes Set-Acl ask for SeSecurityPrivilege), so this copy keeps the inherited DACL and adds
# the current user's entry. The grant, the DLL copy and the rollback below are the shipped code;
# the protected-DACL restore path is covered by the record-order probe above.
function Initialize-ProductFolders {
    param([string]$Root, [string]$Backup, [string]$Apo)
    $me = [System.Security.Principal.WindowsIdentity]::GetCurrent().User
    foreach ($folder in @($Root, $Backup, $Apo)) {
        [void][System.IO.Directory]::CreateDirectory($folder)
        $widened = Get-Acl -LiteralPath $folder
        $widened.AddAccessRule((New-Object System.Security.AccessControl.FileSystemAccessRule($me, 'FullControl', 'ContainerInherit,ObjectInherit', 'None', 'Allow')))
        Set-Acl -LiteralPath $folder -AclObject $widened
    }
}
function Get-Endpoints {
    return @((New-Object psobject -Property @{ Id = $script:z5Guid; Guid = $script:z5Guid; Name = 'probe'; Default = $true; FxKey = $script:z5FxKey }))
}
function Write-SlotValue {
    param([string]$FxKey, [string]$Name, [string]$Clsid)
    $script:z5SlotCalls = $script:z5SlotCalls + 1
    if ($script:z6LockPath -ne '') {
        $script:z6Handle = [System.IO.File]::Open($script:z6LockPath, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, [System.IO.FileShare]::Read)
    }
    throw 'probe: the slot write failed after the dll copy'
}
function New-ApplyProbeCase {
    param([string]$Name)
    $base = Join-Path $z5Base $Name
    [void][System.IO.Directory]::CreateDirectory($base)
    $root = Join-Path $base 'LibreSpatial'
    [void][System.IO.Directory]::CreateDirectory($root)
    $apo = Join-Path $root 'apo'
    [void][System.IO.Directory]::CreateDirectory($apo)
    $fxKey = 'HKCU:\Software\LibreSpatialProbe-' + [guid]::NewGuid().ToString('N') + '\FxProperties'
    [void](New-Item -Path $fxKey -Force)
    Set-ItemProperty -LiteralPath $fxKey -Name (Get-SlotValueName -SlotName 'EFX') -Value '{11111111-2222-3333-4444-555555555555}'
    $product = 'HKCU:\Software\LibreSpatialProbe-' + [guid]::NewGuid().ToString('N')
    [void](New-Item -Path $product -Force)
    $script:z5FxKey = $fxKey
    $script:z5Guid = '{' + [guid]::NewGuid().ToString() + '}'
    $script:ProgramDataRoot = $root
    $script:ApoDir = $apo
    $script:BackupRootDefault = Join-Path $base 'backup'
    $script:ConfigDir = Join-Path $root 'config'
    $script:ConfigPath = Join-Path $script:ConfigDir 'config.json'
    $script:LogDir = Join-Path $root 'logs'
    $script:ProductKey = $product
    $script:ProductKeyName = ('HKCU\' + (ConvertTo-RegSubPath -Path $product))
    $script:ProductSubKey = (ConvertTo-RegSubPath -Path $product)
    return (New-Object psobject -Property @{ Base = $base; Root = $root; Apo = $apo; Product = $product; FxKey = $fxKey; Guid = $script:z5Guid })
}
function Restore-ApplyProbeGlobals {
    $script:ProgramDataRoot = $z5Saved.ProgramDataRoot
    $script:ApoDir = $z5Saved.ApoDir
    $script:BackupRootDefault = $z5Saved.BackupRootDefault
    $script:ConfigDir = $z5Saved.ConfigDir
    $script:ConfigPath = $z5Saved.ConfigPath
    $script:LogDir = $z5Saved.LogDir
    $script:ProductKey = $z5Saved.ProductKey
    $script:ProductKeyName = $z5Saved.ProductKeyName
    $script:ProductSubKey = $z5Saved.ProductSubKey
}
function Get-SddlOf {
    param([string]$Path)
    return (Get-Acl -LiteralPath $Path).GetSecurityDescriptorSddlForm([System.Security.AccessControl.AccessControlSections]::All)
}

# case A: Apply fails after the grant, before the DLL copy
$z5CaseA = New-ApplyProbeCase -Name 'before-copy'
$z5OwnFile = Join-Path $z5CaseA.Apo 'keep-me.txt'
[void][System.IO.File]::WriteAllText($z5OwnFile, 'kept')
$z5FolderA = Get-FolderAclSddl -Path $z5CaseA.Apo
$z5ChildA = Get-SddlOf -Path $z5OwnFile
$z5ErrA = ''
$z5ExitA = -1
try {
    $z5ExitA = Invoke-Apply -EndpointGuidArg $z5CaseA.Guid -SlotArg 'EFX' -DllPathArg (Join-Path $z5CaseA.Base 'missing.dll') -ApplyArg -NoRestartArg -IsAdminArg $true
} catch { $z5ErrA = $_.Exception.Message }
Restore-ApplyProbeGlobals
Expect 'apply fails at the requested point, before the dll copy' $z5ErrA ''
Expect 'a failed apply before the dll copy reports failure' $z5ExitA 1
Expect 'the apo folder is byte-exact after a failure before the dll copy' (Get-FolderAclSddl -Path $z5CaseA.Apo) $z5FolderA
Expect 'the file in the apo folder is byte-exact after a failure before the dll copy' (Get-SddlOf -Path $z5OwnFile) $z5ChildA
Expect 'no dll is copied when apply fails before the copy' ([System.IO.File]::Exists((Join-Path $z5CaseA.Apo $z5ExpectedDll))) 'False'
Remove-Item -LiteralPath $z5CaseA.FxKey -Recurse -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath $z5CaseA.Product -Recurse -Force -ErrorAction SilentlyContinue

# case B: Apply fails after the DLL copy - the DLL it created goes, the folder comes back
$z5CaseB = New-ApplyProbeCase -Name 'after-copy'
$z5FolderB = Get-FolderAclSddl -Path $z5CaseB.Apo
$z5CallsBefore = $script:z5SlotCalls
$z5ErrB = ''
$z5ExitB = -1
try {
    $z5ExitB = Invoke-Apply -EndpointGuidArg $z5CaseB.Guid -SlotArg 'EFX' -DllPathArg $z5Source -ApplyArg -NoRestartArg -IsAdminArg $true
} catch { $z5ErrB = $_.Exception.Message }
Restore-ApplyProbeGlobals
Expect 'apply fails at the requested point, after the dll copy' $z5ErrB ''
Expect 'a failed apply after the dll copy reports failure' $z5ExitB 1
Expect 'apply reached the slot write, so the dll was copied before the failure' ($script:z5SlotCalls - $z5CallsBefore) 1
Expect 'a dll the install created is deleted by rollback' ([System.IO.File]::Exists((Join-Path $z5CaseB.Apo $z5ExpectedDll))) 'False'
Expect 'the apo folder is byte-exact after a failure after the dll copy' (Get-FolderAclSddl -Path $z5CaseB.Apo) $z5FolderB
Remove-Item -LiteralPath $z5CaseB.FxKey -Recurse -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath $z5CaseB.Product -Recurse -Force -ErrorAction SilentlyContinue

# case B2: the DLL was already there - rollback keeps it and puts its own ACL back
$z5CaseC = New-ApplyProbeCase -Name 'after-copy-existing'
$z5Existing = Join-Path $z5CaseC.Apo $z5ExpectedDll
[void][System.IO.File]::WriteAllText($z5Existing, 'previous build')
$z5FolderC = Get-FolderAclSddl -Path $z5CaseC.Apo
$z5DllC = Get-PathAclSddl -Path $z5Existing
$z5ExitC = -1
$z5ErrC = ''
try {
    $z5ExitC = Invoke-Apply -EndpointGuidArg $z5CaseC.Guid -SlotArg 'EFX' -DllPathArg $z5Source -ApplyArg -NoRestartArg -IsAdminArg $true
} catch { $z5ErrC = $_.Exception.Message }
Restore-ApplyProbeGlobals
Expect 'apply fails after the dll copy over an existing dll' $z5ErrC ''
Expect 'a failed apply over an existing dll reports failure' $z5ExitC 1
Expect 'a dll that existed before the install is kept by rollback' ([System.IO.File]::Exists($z5Existing)) 'True'
Expect 'a dll that existed before the install gets its own acl back' (Get-PathAclSddl -Path $z5Existing) $z5DllC
Expect 'the apo folder is byte-exact after a failure over an existing dll' (Get-FolderAclSddl -Path $z5CaseC.Apo) $z5FolderC
Remove-Item -LiteralPath $z5CaseC.FxKey -Recurse -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath $z5CaseC.Product -Recurse -Force -ErrorAction SilentlyContinue

# case B3: the DLL cannot be deleted (another process still holds it) - the LOCAL SERVICE entry
# still has to go, so the apo folder is not left with an effect nobody can remove
$z5CaseD = New-ApplyProbeCase -Name 'after-copy-locked'
$z5Locked = Join-Path $z5CaseD.Apo $z5ExpectedDll
$z5FolderD = Get-FolderAclSddl -Path $z5CaseD.Apo
$script:z6LockPath = $z5Locked
$z5ExitD = -1
$z5ErrD = ''
try {
    $z5ExitD = Invoke-Apply -EndpointGuidArg $z5CaseD.Guid -SlotArg 'EFX' -DllPathArg $z5Source -ApplyArg -NoRestartArg -IsAdminArg $true
} catch { $z5ErrD = $_.Exception.Message }
$script:z6LockPath = ''
Expect 'apply fails after the dll copy when the dll is held open' $z5ErrD ''
Expect 'a failed apply over a held dll reports failure' $z5ExitD 1
Expect 'a held dll is left in place' ([System.IO.File]::Exists($z5Locked)) 'True'
if ([System.IO.File]::Exists($z5Locked)) {
    $z5LockedSddl = Get-PathAclSddl -Path $z5Locked
    Expect 'a held dll keeps no LOCAL SERVICE entry' ($z5LockedSddl.Contains(';;;LS)') -or $z5LockedSddl.Contains(';;;S-1-5-19)')) 'False'
}
if ($null -ne $script:z6Handle) { $script:z6Handle.Close(); $script:z6Handle = $null }
Restore-ApplyProbeGlobals
Expect 'the apo folder is byte-exact after a failure over a held dll' (Get-FolderAclSddl -Path $z5CaseD.Apo) $z5FolderD
Remove-Item -LiteralPath $z5CaseD.FxKey -Recurse -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath $z5CaseD.Product -Recurse -Force -ErrorAction SilentlyContinue

# 11d Restore runs as the MSI's RestoreApo custom action, which is Return="check": a throw there
# rolls the uninstall back. Once the registry is restored, an ACL that cannot be put back
# byte-exact has to be reported and the restore finished, and one bad path must not stop the
# paths after it. Rollback (strict) restores every path too, then throws once naming the bad ones.
$z7Root = Join-Path $sandboxRoot 'restore-lenient'
[void][System.IO.Directory]::CreateDirectory($z7Root)
$z7Me = [System.Security.Principal.WindowsIdentity]::GetCurrent().User.Value
$z7Bad = Join-Path $z7Root 'bad.txt'
[void][System.IO.File]::WriteAllText($z7Bad, 'b')
$z7Good = Join-Path $z7Root 'good.txt'
[void][System.IO.File]::WriteAllText($z7Good, 'g')
$z7GoodSddl = Get-PathAclSddl -Path $z7Good
$z7RootSddl = Get-PathAclSddl -Path $z7Root
$z7Children = @(
    [ordered]@{ Path = 'bad.txt'; Sddl = 'not a descriptor'; Directory = $false },
    [ordered]@{ Path = 'good.txt'; Sddl = $z7GoodSddl; Directory = $false }
)
& icacls.exe $z7Good /grant ('*' + $z7Me + ':(R)') | Out-Null
$z7Err = ''
$z7Failures = @()
try { $z7Failures = @(Restore-AclRecord -Path $z7Root -Sddl $z7RootSddl -Children $z7Children -Lenient) } catch { $z7Err = $_.Exception.Message }
Expect 'a lenient ACL restore does not throw on a path it cannot restore' $z7Err ''
Expect 'a lenient ACL restore reports the path it could not restore' (@($z7Failures).Count) 1
Expect 'the lenient report names the path' ((@($z7Failures) -join ';') -like '*bad.txt*') 'True'
Expect 'a lenient ACL restore still restores the paths after the failure' (Get-PathAclSddl -Path $z7Good) $z7GoodSddl
& icacls.exe $z7Good /grant ('*' + $z7Me + ':(R)') | Out-Null
$z7StrictErr = ''
try { [void](Restore-AclRecord -Path $z7Root -Sddl $z7RootSddl -Children $z7Children) } catch { $z7StrictErr = $_.Exception.Message }
Expect 'a strict ACL restore throws naming the path it could not restore' ($z7StrictErr -like '*bad.txt*') 'True'
Expect 'a strict ACL restore still restores the other paths first' (Get-PathAclSddl -Path $z7Good) $z7GoodSddl
$z7RestoreText = (Get-Command Invoke-RestoreOne).Definition
Expect 'restore puts the ACL record back leniently' ($z7RestoreText -match 'Restore-AclRecord[^\r\n]*-Lenient') 'True'

Remove-Item -LiteralPath $sandboxRoot -Recurse -Force -ErrorAction SilentlyContinue
if ($script:Failures -gt 0) {
    Write-Host ('installer check: ' + $script:Failures + ' failure(s)')
    exit 1
}
Write-Host ('installer check: all checks passed (' + $script:Checks + ' checks)')
exit 0
