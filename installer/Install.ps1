[CmdletBinding()]
param(
    [string]$SourceRoot,
    [string]$Destination,
    [string]$SaveSourceRoot,
    [switch]$CheckOnly,
    [ValidateSet('Auto','2','3','Both','Judgment','j','All')][string]$Game = 'Auto'
)

$ErrorActionPreference = 'Stop'
$utf8 = New-Object System.Text.UTF8Encoding($false)
if ([string]::IsNullOrWhiteSpace($SourceRoot)) {
    Add-Type -AssemblyName System.Windows.Forms
    $picker = New-Object System.Windows.Forms.OpenFileDialog
    try {
        $picker.Title = 'Choose CogBox.exe in your COGBox 0.6.9 installation'
        $picker.Filter = 'COGBox launcher (CogBox.exe)|CogBox.exe'
        if ($picker.ShowDialog() -ne [System.Windows.Forms.DialogResult]::OK) {
            Write-Host 'Installation cancelled.'
            return
        }
        $SourceRoot = $picker.FileName
    } finally { $picker.Dispose() }
}
if (Test-Path -LiteralPath $SourceRoot -PathType Leaf) {
    if ([IO.Path]::GetFileName($SourceRoot) -ne 'CogBox.exe') { throw 'Choose CogBox.exe or its containing folder.' }
    $SourceRoot = Split-Path -LiteralPath $SourceRoot
}
$SourceRoot = (Resolve-Path -LiteralPath $SourceRoot).ProviderPath.TrimEnd('\')
if (-not $Destination) { $Destination = Join-Path (Split-Path $SourceRoot -Parent) 'CogBox-VR-0.6.9' }
$Destination = [IO.Path]::GetFullPath($Destination).TrimEnd('\')
$payload = Join-Path $PSScriptRoot 'bin'
$marker = Join-Path $Destination '.cogbox-vr-source-0.6.9'
$locales = @('de','es','fr','hu','it','ja','ko','pl','pt-BR','ru','zh-Hans')

function Require-File([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { throw "Missing file: $Path" }
}
function Read-SHA256([string]$Path) {
    $sha = [Security.Cryptography.SHA256]::Create()
    $stream = [IO.File]::OpenRead($Path)
    try {
        $actual = [BitConverter]::ToString($sha.ComputeHash($stream)).Replace('-','')
    } finally { $stream.Dispose(); $sha.Dispose() }
    return $actual
}
function Require-Build([string]$Path, [string]$Hash) {
    Require-File $Path
    if ((Read-SHA256 $Path) -ne $Hash) {
        throw "Unsupported binary: $Path. This VR package requires the supported COGBox 0.6.9 release."
    }
}
function Ensure-Directory([string]$Path) { [void][IO.Directory]::CreateDirectory($Path) }
function Copy-Tree([string]$From, [string]$To, [switch]$Seed, [switch]$SkipGenerated) {
    if (-not (Test-Path -LiteralPath $From -PathType Container)) { return }
    # Do not traverse reparse points or remove any files in the private profile.
    $switches = @('/E','/XJ','/R:1','/W:1','/NFL','/NDL','/NJH','/NJS','/NP')
    if ($Seed) { $switches += @('/XC','/XN','/XO') }
    if ($SkipGenerated) { $switches += @('/XD','ini-edits','mod-overlay') }
    & robocopy.exe $From $To @switches | Out-Null
    if ($LASTEXITCODE -gt 7) { throw "Copy failed ($LASTEXITCODE): $From to $To" }
}
function Read-Setting([string[]]$Lines, [string]$Section, [string]$Name, [string]$Fallback, [switch]$CheckPresence) {
    $active = $false
    foreach ($line in $Lines) {
        if ($line -match '^\s*\[([^]]+)\]') { $active = $Matches[1] -eq $Section }
        elseif ($active -and $line -match ('^\s*' + [regex]::Escape($Name) + '\s*=\s*(.*?)\s*$')) {
            if ($CheckPresence) { return $true }
            if ($Matches[1]) { return $Matches[1] }
        }
    }
    return $Fallback
}
function Update-Ini([string]$File, [string]$Section, [hashtable]$Values) {
    $lines = New-Object 'System.Collections.Generic.List[string]'
    $active = $false
    $found = $false
    $remaining = $Values.Clone()
    foreach ($line in [IO.File]::ReadAllLines($File)) {
        if ($line -match '^\s*\[([^]]+)\]') {
            if ($active) {
                foreach ($key in ($remaining.Keys | Sort-Object)) { $lines.Add("$key=$($remaining[$key])") }
                $remaining.Clear()
            }
            $active = $Matches[1] -eq $Section
            if ($active) { $found = $true }
        } elseif ($active -and $line -match '^\s*([^=;#]+?)\s*=') {
            $key = $Matches[1].Trim()
            if ($Values.ContainsKey($key)) {
                if ($remaining.ContainsKey($key)) { $lines.Add("$key=$($Values[$key])"); $remaining.Remove($key) }
                continue
            }
        }
        $lines.Add($line)
    }
    if (-not $found) { $lines.Add(""); $lines.Add("[$Section]") }
    foreach ($key in ($remaining.Keys | Sort-Object)) { $lines.Add("$key=$($remaining[$key])") }
    [IO.File]::WriteAllLines($File, $lines, $utf8)
}

function Find-ContentRoot([string]$Title, [string]$Key, [string]$Suffix, [string]$ExpectedFile) {
    foreach ($root in @($SourceRoot,$SaveSourceRoot) | Select-Object -Unique) {
        $lines = if ($root -eq $SourceRoot) { $originalIni } else { $saveIni }
        $registered = Read-Setting $lines $Title $Key ''
        foreach ($candidate in @($registered,(Join-Path (Join-Path $root $Title) $Suffix))) {
            if (-not $candidate) { continue }
            if (-not [IO.Path]::IsPathRooted($candidate)) { $candidate = Join-Path $root $candidate }
            if (Test-Path -LiteralPath (Join-Path $candidate $ExpectedFile) -PathType Leaf) { return $candidate }
        }
    }
}

function Copy-LauncherPreferences([string[]]$From, [string]$To, [switch]$PreferSource) {
    $existing = [IO.File]::ReadAllLines($To)
    $sections = @{}
    $section = ''
    foreach ($line in $From) {
        if ($line -match '^\s*\[([^]]+)\]') { $section = $Matches[1]; continue }
        if ($section -notin @('Launcher','Front','Profile','Profiles','LastPlayed','PlayTime')) { continue }
        if ($line -notmatch '^\s*([^=;#]+?)\s*=\s*(.*?)\s*$') { continue }
        $key = $Matches[1].Trim()
        $value = $Matches[2]
        if (-not $PreferSource -and (Read-Setting $existing $section $key '')) { continue }
        if (-not $sections.ContainsKey($section)) { $sections[$section] = @{} }
        $sections[$section][$key] = $value
    }
    foreach ($section in $sections.Keys) { Update-Ini $To $section $sections[$section] }
}

function Copy-UserProfiles([string]$From, [string]$To) {
    if (-not (Test-Path -LiteralPath $From -PathType Container)) { return }
    foreach ($directory in Get-ChildItem -LiteralPath $From -Directory) {
        if ($directory.Name -match '^user(?:-p[1-9][0-9]*)?$') {
            Copy-Tree $directory.FullName (Join-Path $To $directory.Name) -Seed -SkipGenerated
        }
    }
}

if ($Destination -eq $SourceRoot -or
    ($Destination + '\').StartsWith($SourceRoot + '\', [StringComparison]::OrdinalIgnoreCase) -or
    ($SourceRoot + '\').StartsWith($Destination + '\', [StringComparison]::OrdinalIgnoreCase)) {
    throw 'The VR profile must be outside the original COGBox installation.'
}
Require-Build (Join-Path $SourceRoot 'CogBox.exe') 'f01dd5407db6f673a9161785c09cc983777a4046fefc440d7a5cebaae544f1b5'
Require-Build (Join-Path $SourceRoot 'shared\dxcompiler.dll') '0689e2fee0a1c9df8662a59680469f24e2a3ad7ce6bbbcc9284f7a83172bfc59'
Require-Build (Join-Path $SourceRoot 'shared\dxil.dll') '64be2368211d257a038a7d4ea6bb3e24c878eb8d588c7b8414fccf759b69c2ac'
foreach ($name in @('SDL3.dll','avcodec-63.dll','avutil-61.dll')) { Require-File (Join-Path $SourceRoot $name) }
Require-File (Join-Path $PSScriptRoot 'Apply-TitlePatch.ps1')
$originalIni = @()
$oldIni = Join-Path $SourceRoot 'CogBox.ini'
if (Test-Path -LiteralPath $oldIni -PathType Leaf) { $originalIni = [IO.File]::ReadAllLines($oldIni) }
if ($SaveSourceRoot) {
    $SaveSourceRoot = (Resolve-Path -LiteralPath $SaveSourceRoot).ProviderPath.TrimEnd('\')
    if ($SaveSourceRoot -eq $Destination) { throw 'Choose another installation as the save source.' }
} else { $SaveSourceRoot = $SourceRoot }
$saveIni = @()
$oldSaveIni = Join-Path $SaveSourceRoot 'CogBox.ini'
if (Test-Path -LiteralPath $oldSaveIni -PathType Leaf) { $saveIni = [IO.File]::ReadAllLines($oldSaveIni) }
$titles = @(
    @{ Id='2'; Title='Gears2'; PortFolder='port-tu6'; PortKey='PortTu'; Command='gears2'; Shortcut='Gears 2 VR.cmd'; Update='TU6' }
    @{ Id='3'; Title='Gears3'; PortFolder='port-tu6'; PortKey='PortTu'; Command='gears3'; Shortcut='Gears 3 VR.cmd'; Update='TU6' }
    @{ Id='j'; Title='Judgment'; PortFolder='port'; PortKey='PortDisc'; Command='judgment'; Shortcut='Judgment VR.cmd'; Update='TU4' }
)
if ($Game -eq 'Judgment') { $Game = 'j' }
$games = @(foreach ($info in $titles) {
    $id = $info.Id
    if ($Game -eq 'Both' -and $id -eq 'j') { continue }
    if ($Game -notin @('Auto','All','Both') -and $Game -ne $id) { continue }
    $title = $info.Title
    $folder = Join-Path $SourceRoot $title
    $data = Find-ContentRoot $title 'GameFolder' 'game\extracted' 'default.xex'
    $update = Find-ContentRoot $title 'UpdateFolder' 'game\update' 'default.xexp'
    if ($Game -eq 'Auto' -and (-not $data -or -not $update)) {
        Write-Host "Skipping $title (base game or $($info.Update) unavailable)"
        continue
    }
    if (-not $data -or -not $update) { throw "Register the base game and $($info.Update) for $title in COGBox." }
    $port = Join-Path $folder $info.PortFolder
    $patch = Get-Content -LiteralPath (Join-Path $PSScriptRoot "patches/gow$id.json") -Raw | ConvertFrom-Json
    Require-Build (Join-Path $port "gow$id.exe") $patch.inputSha256
    Require-Build (Join-Path $port 'rexruntime.dll') '54f6985bfbff37a5f12def441ec5cc3abd4417e06a29ffbeea9dcbfb7f4939e1'
    Require-Build (Join-Path $port 'D3D12\D3D12Core.dll') 'de33d6921ae9284f789682475793207051e129f67e305dda9ad06d5748fb8324'
    Require-Build (Join-Path $port 'rexgpu-xenos.dll') 'd8a30f4423b6216ffa0213f51144d6e4c20eb02efbcdb15ed605c67e64dbddee'
    [pscustomobject]@{ Id=$id; Title=$title; Folder=$folder; Data=$data; Update=$update; Port=$port
        PortFolder=$info.PortFolder; PortKey=$info.PortKey; Command=$info.Command; Shortcut=$info.Shortcut; UpdateName=$info.Update }
})
if (-not $games.Count) { throw 'Add Gears 2 or 3 with TU6, or Judgment with TU4, in COGBox first.' }

$payloadManifest = Join-Path $PSScriptRoot 'runtime-sha256.json'
Require-File $payloadManifest
$vrTemplate = Join-Path $PSScriptRoot 'CogBoxVR.ini'
Require-File $vrTemplate
$payloadHashes = Get-Content -LiteralPath $payloadManifest -Raw | ConvertFrom-Json
foreach ($name in @('CogBox.exe','CogBoxVR.dll','openxr_loader.dll') + @($locales | ForEach-Object { "lang/$_.txt" })) {
    $expected = $payloadHashes.$name
    if ($expected -notmatch '^[a-fA-F0-9]{64}$') { throw "Missing packaged runtime checksum for $name" }
    Require-Build (Join-Path $payload $name) $expected
}

if ($CheckOnly) {
    foreach ($entry in $games) {
        Write-Output "$($entry.Title) port and VR payload verified. Base game: $($entry.Data)  Update folder (expected $($entry.UpdateName)): $($entry.Update)"
    }
    return
}

$existingProfile = Test-Path -LiteralPath $Destination -PathType Container
if ($existingProfile) {
    if (-not (Test-Path -LiteralPath $marker -PathType Leaf) -or
        [IO.File]::ReadAllText($marker).Trim() -ne $SourceRoot) {
        throw "Destination is not a VR profile for this installation: $Destination"
    }
    # COGBox creates a per-profile DLC junction to the first profile's DLC. Robocopy skips it.
    $links = @((Get-Item -LiteralPath $Destination -Force)) + @(Get-ChildItem -LiteralPath $Destination -Force -Recurse -Attributes ReparsePoint)
    foreach ($link in $links | Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint }) {
        $relative = $link.FullName.Substring($Destination.Length).TrimStart('\')
        if ($relative -match '^(Gears[123]|Judgment)\\user-p[1-9][0-9]*\\0000000000000000$') {
            $dlc = Join-Path $Destination "$($Matches[1])\user\0000000000000000"
            if ($link.LinkType -eq 'Junction' -and ($link.Target -contains $dlc)) { continue }
        }
        throw "Unexpected linked path in the VR profile: $($link.FullName)"
    }
} else {
    Ensure-Directory $Destination
    [IO.File]::WriteAllText($marker, $SourceRoot, $utf8)
}
$lock = [IO.File]::Open((Join-Path $Destination '.install.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
try {
    $active = Get-Process -Name CogBox,gow2,gow3,gowj -ErrorAction SilentlyContinue | Where-Object {
        -not $_.Path -or $_.Path.StartsWith($Destination + '\',[StringComparison]::OrdinalIgnoreCase)
    }
    if ($active) { throw 'Close the VR profile before updating it.' }
    if ($existingProfile) {
        $backup = Join-Path $Destination ('_old-files\vr-0.6.2-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + [guid]::NewGuid().ToString('N').Substring(0,8))
        $files = @('CogBox.exe','CogBox.ini','CogBoxVR.ini','settings.ini','extra-args.txt')
        $files += @($locales | ForEach-Object { "lang\$_.txt" })
        foreach ($entry in $games) {
            $files += "$($entry.Title)\$($entry.PortFolder)\CogBoxVR.dll"
            $files += $entry.Shortcut
        }
        foreach ($relative in $files) {
            $current = Join-Path $Destination $relative
            if (Test-Path -LiteralPath $current -PathType Leaf) {
                $saved = Join-Path $backup $relative
                Ensure-Directory ([IO.Path]::GetDirectoryName($saved))
                [IO.File]::Copy($current,$saved)
            }
        }
    }
    foreach ($file in Get-ChildItem -LiteralPath $SourceRoot -File) {
        if ($file.Name -in @('SDL3.dll','avcodec-63.dll','avutil-61.dll','LICENSE.txt','LEGAL.md','PRIVACY.md')) {
            Copy-Item -LiteralPath $file.FullName -Destination $Destination -Force
        }
    }
    foreach ($dir in @('assets','lang','licenses','prompts','recipes','shared')) {
        Copy-Tree (Join-Path $SourceRoot $dir) (Join-Path $Destination $dir)
    }
    foreach ($root in @($SaveSourceRoot,$SourceRoot) | Select-Object -Unique) {
        Copy-Tree (Join-Path $root 'covers') (Join-Path $Destination 'covers') -Seed
    }
    $config = Join-Path $Destination 'CogBox.ini'
    $settings = Join-Path $Destination 'settings.ini'
    $newConfig = -not (Test-Path -LiteralPath $config)
    $newSettings = -not (Test-Path -LiteralPath $settings)
    foreach ($ini in @('CogBox.ini','settings.ini')) {
        $outputIni = Join-Path $Destination $ini
        if (-not (Test-Path -LiteralPath $outputIni)) {
            $sourceIni = Join-Path $SourceRoot $ini
            if ($ini -eq 'settings.ini' -and (Test-Path -LiteralPath (Join-Path $SaveSourceRoot $ini))) {
                $sourceIni = Join-Path $SaveSourceRoot $ini
            }
            if (Test-Path -LiteralPath $sourceIni -PathType Leaf) { Copy-Item -LiteralPath $sourceIni -Destination $outputIni }
            else { [IO.File]::WriteAllText($outputIni, '', $utf8) }
        }
    }
    Copy-LauncherPreferences $saveIni $config -PreferSource:($newConfig -and $SaveSourceRoot -ne $SourceRoot)
    Copy-LauncherPreferences $originalIni $config
    foreach ($other in @(@('Gears1','gow1.exe'),@('Judgment','gowj.exe'))) {
        $title,$exeName = $other
        if ($title -eq 'Judgment' -and ($games.Title -contains $title -or
            (Test-Path -LiteralPath (Join-Path $Destination 'Judgment\port\gowj.exe') -PathType Leaf))) { continue }
        $data = Find-ContentRoot $title 'GameFolder' 'game\extracted' 'default.xex'
        $update = Find-ContentRoot $title 'UpdateFolder' 'game\update' 'default.xexp'
        $desktopPort = Join-Path $SourceRoot "$title\port\$exeName"
        if ($data -and $update -and (Test-Path -LiteralPath $desktopPort -PathType Leaf)) {
            Update-Ini $config $title @{GameFolder=$data;UpdateFolder=$update;OwnFolder=1;PortDisc=$desktopPort}
            $to = Join-Path $Destination $title
            $from = Join-Path $SaveSourceRoot $title
            if (-not (Test-Path -LiteralPath (Join-Path $from 'user'))) { $from = Join-Path $SourceRoot $title }
            if (-not (Test-Path -LiteralPath (Join-Path $to '.initial-user-copy-complete'))) {
                Ensure-Directory $to
                Copy-UserProfiles $from $to
                [IO.File]::WriteAllText((Join-Path $to '.initial-user-copy-complete'),$from,$utf8)
            }
        }
    }
    $display = @{
        Fullscreen=0; WindowSize=5; FrameCapList=2; FrameCap=5; Vsync='false'; HDR='false'; Api=0; Resolution=2;
        Ultrawide='false'; Preset=3; FrameGen=0; SceneMode=0; AAMode=0; MotionBlur='false'; DoF='false'; FpsMode=0;
        Fov=130; LowLag='false'
    }
    $vrConfig = Join-Path $Destination 'CogBoxVR.ini'
    if (-not (Test-Path -LiteralPath $vrConfig)) {
        Copy-Item -LiteralPath $vrTemplate -Destination $vrConfig
    } else {
        $current = [IO.File]::ReadAllLines($vrConfig)
        $defaults = [IO.File]::ReadAllLines($vrTemplate)
        $missing = @{}
        foreach ($key in @('RenderScale','PanelDistanceMeters','GameCameraForwardMeters','HUDScale','StickDeadZonePercent')) {
            if (-not (Read-Setting $current 'VR' $key '' -CheckPresence)) {
                $missing[$key] = Read-Setting $defaults 'VR' $key ''
            }
        }
        if ($missing.Count) { Update-Ini $vrConfig 'VR' $missing }
    }
    if ($newSettings) { Update-Ini $settings 'General' $display }
    foreach ($entry in $games) {
        $target = Join-Path $Destination $entry.Title
        $port = Join-Path $target $entry.PortFolder
        $alreadyInstalled = Test-Path -LiteralPath (Join-Path $port 'CogBoxVR.dll') -PathType Leaf
        Ensure-Directory $port
        Copy-Tree (Join-Path $entry.Port 'D3D12') (Join-Path $port 'D3D12')
        Copy-Tree (Join-Path $entry.Folder 'licenses') (Join-Path $target 'licenses')
        foreach ($name in @('rexruntime.dll','rexgpu-xenos.dll')) {
            $sourceFile = Join-Path $entry.Port $name
            if (Test-Path -LiteralPath $sourceFile -PathType Leaf) {
                Copy-Item -LiteralPath $sourceFile -Destination $port -Force
            }
        }
        $seedMarker = Join-Path $target '.initial-user-copy-complete'
        if (-not (Test-Path -LiteralPath $seedMarker)) {
            $chosenUser = Join-Path (Join-Path $SaveSourceRoot $entry.Title) 'user'
            if ($SaveSourceRoot -ne $SourceRoot -and -not (Test-Path -LiteralPath $chosenUser -PathType Container)) { throw "No user folder for $($entry.Title) in the chosen save source." }
            Copy-UserProfiles (Split-Path -Parent $chosenUser) $target
            Copy-Tree (Join-Path $entry.Folder 'mods') (Join-Path $target 'mods') -Seed
            [IO.File]::WriteAllText($seedMarker, $chosenUser, $utf8)
        }
        foreach ($dir in @('user','logs','shadercache')) { Ensure-Directory (Join-Path $target $dir) }
        $paths = @{GameFolder=$entry.Data; UpdateFolder=$entry.Update; OwnFolder=1}
        $paths[$entry.PortKey] = Join-Path $port "gow$($entry.Id).exe"
        Update-Ini $config $entry.Title $paths
        if ($newSettings -or -not $alreadyInstalled) {
            $titleDefaults = $display.Clone()
            $titleDefaults['Shake'] = 2
            Update-Ini $settings $entry.Title $titleDefaults
        }
        foreach ($name in @('CogBoxVR.dll','openxr_loader.dll')) {
            Copy-Item -LiteralPath (Join-Path $payload $name) -Destination (Join-Path $port $name) -Force
        }
        $exe = "gow$($entry.Id).exe"
        & (Join-Path $PSScriptRoot 'Apply-TitlePatch.ps1') -Original (Join-Path $entry.Port $exe) -Output (Join-Path $port $exe) -Title $entry.Id
        $launch = @(
            '@echo off'
            'setlocal'
            'if not defined COGBOX_VR_DUAL_RESOLVE set "COGBOX_VR_DUAL_RESOLVE=1"'
            'if not defined COGBOX_VR_FAST_BINDINGS set "COGBOX_VR_FAST_BINDINGS=1"'
            'if not defined COGBOX_VR_INDEX_REUSE set "COGBOX_VR_INDEX_REUSE=1"'
            'cd /d "%~dp0"'
            ('start "" "%~dp0CogBox.exe" --play {0}' -f $entry.Command)
        )
        $batch = [string]::Join("`r`n", $launch) + "`r`n"
        [IO.File]::WriteAllText((Join-Path $Destination $entry.Shortcut), $batch, [Text.Encoding]::ASCII)
    }
    $extraFile = Join-Path $Destination 'extra-args.txt'
    if (Test-Path -LiteralPath $extraFile -PathType Leaf) {
        $existingArgs = [IO.File]::ReadAllText($extraFile)
        if ($existingArgs -notmatch '(?m)^\s*--gow2_renderer_threaded_recording(?:=|\s|$)') {
            [IO.File]::AppendAllText($extraFile, "`r`n--gow2_renderer_threaded_recording=false`r`n", $utf8)
        }
    } else {
        [IO.File]::WriteAllLines($extraFile, [string[]]@('--gow2_renderer_threaded_recording=false'), $utf8)
    }
    $localeDir = Join-Path $Destination 'lang'
    Ensure-Directory $localeDir
    foreach ($locale in $locales) {
        Copy-Item -LiteralPath (Join-Path $payload "lang\$locale.txt") -Destination $localeDir -Force
    }
    Copy-Item -LiteralPath (Join-Path $payload 'CogBox.exe') -Destination $Destination -Force
    Write-Output "VR profile ready: $Destination"
} finally {
    $lock.Dispose()
}
