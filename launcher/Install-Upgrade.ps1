#Requires -Version 5.1
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$ProfileRoot,
    [Parameter(Mandatory)][string]$LauncherSourceRoot,
    [string]$RendererDll
)

$ErrorActionPreference = 'Stop'
$profilePath = (Resolve-Path -LiteralPath $ProfileRoot).ProviderPath
$launcherPath = (Resolve-Path -LiteralPath $LauncherSourceRoot).ProviderPath

function Set-IniValue {
    param([string]$Content, [string]$Section, [string]$Key, [string]$Value, [switch]$KeepExisting)

    $newline = "`n"
    if ($Content.Contains("`r`n")) { $newline = "`r`n" }
    $sectionPattern = '(?im)^[ \t]*\[' + [regex]::Escape($Section) + '\][^\r\n]*(?:\r?\n|$)'
    $header = [regex]::Match($Content, $sectionPattern)
    if (!$header.Success) {
        return $Content.TrimEnd("`r", "`n") + "$newline$newline[$Section]$newline$Key=$Value$newline"
    }

    $start = $header.Index + $header.Length
    $tail = $Content.Substring($start)
    $nextHeader = [regex]::Match($tail, '(?m)^[ \t]*\[')
    $length = $tail.Length
    if ($nextHeader.Success) { $length = $nextHeader.Index }
    $body = $tail.Substring(0, $length)
    $keyPattern = '(?im)^[ \t]*' + [regex]::Escape($Key) + '[ \t]*=[^\r\n]*'
    if ([regex]::IsMatch($body, $keyPattern)) {
        if ($KeepExisting) { return $Content }
        $body = [regex]::Replace($body, $keyPattern, "$Key=$Value")
    } else {
        if (($body.Length -gt 0 -and !$body.EndsWith("`n")) -or !$header.Value.EndsWith("`n")) {
            $body += $newline
        }
        $body = $body + "$Key=$Value$newline"
    }
    return $Content.Substring(0, $start) + $body + $tail.Substring($length)
}

foreach ($file in '.cogbox-vr-source-0.6.9', 'CogBox.exe', 'CogBoxVR.ini', 'settings.ini') {
    if (!(Test-Path -LiteralPath (Join-Path $profilePath $file) -PathType Leaf)) {
        throw "Choose an installed COGBox 0.6.9 VR profile. Missing $file in $profilePath."
    }
}

$copies = [ordered]@{
    'CogBox.exe' = Join-Path $launcherPath 'build/CogBox.exe'
}
foreach ($culture in 'de', 'es', 'fr', 'hu', 'it', 'ja', 'ko', 'pl', 'pt-BR', 'ru', 'zh-Hans') {
    $relative = "lang/$culture.txt"
    $copies[$relative] = Join-Path $launcherPath $relative
}
if ($RendererDll) {
    $rendererPath = (Resolve-Path -LiteralPath $RendererDll).ProviderPath
    if ([IO.Path]::GetFileName($rendererPath) -ne 'CogBoxVR.dll' -or ![IO.File]::Exists($rendererPath)) {
        throw 'Choose the built CogBoxVR.dll file.'
    }
    $foundPort = $false
    foreach ($port in 'Gears2/port-tu6', 'Gears3/port-tu6', 'Judgment/port') {
        $relative = "$port/CogBoxVR.dll"
        if (Test-Path -LiteralPath (Join-Path $profilePath $relative) -PathType Leaf) {
            $copies[$relative] = $rendererPath
            $foundPort = $true
        }
    }
    if (!$foundPort) { throw 'The profile has no installed VR ports to upgrade.' }
}
foreach ($source in $copies.Values) {
    if (!(Test-Path -LiteralPath $source -PathType Leaf)) { throw "Missing launcher build file $source." }
}

$iniFiles = [ordered]@{}
$iniFiles['CogBoxVR.ini'] = Set-IniValue ([IO.File]::ReadAllText((Join-Path $profilePath 'CogBoxVR.ini'))) VR StickDeadZonePercent 3 -KeepExisting
$settings = [IO.File]::ReadAllText((Join-Path $profilePath 'settings.ini'))
foreach ($game in 'Gears2', 'Gears3', 'Judgment') {
    $settings = Set-IniValue $settings $game Shake 2
}
$iniFiles['settings.ini'] = $settings

$backup = Join-Path $profilePath ('_old-files/vr-upgrade-' + [guid]::NewGuid().ToString('N'))
$targets = @($copies.Keys) + @($iniFiles.Keys)
foreach ($relative in $targets) {
    $original = Join-Path $profilePath $relative
    if (Test-Path -LiteralPath $original -PathType Leaf) {
        $saved = Join-Path $backup $relative
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($saved)) | Out-Null
        [IO.File]::Copy($original, $saved)
    }
}

$attempted = [System.Collections.Generic.List[string]]::new()
try {
    foreach ($relative in $targets) {
        $target = Join-Path $profilePath $relative
        $attempted.Add($relative)
        if ($copies.Contains($relative)) {
            [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target)) | Out-Null
            [IO.File]::Copy($copies[$relative], $target, $true)
        } else {
            [IO.File]::WriteAllText($target, $iniFiles[$relative])
        }
    }
} catch {
    $failure = $_
    foreach ($relative in $attempted) {
        $target = Join-Path $profilePath $relative
        $saved = Join-Path $backup $relative
        try {
            if ([IO.File]::Exists($saved)) { [IO.File]::Copy($saved, $target, $true) }
            else { [IO.File]::Delete($target) }
        } catch {
            Write-Warning "Could not restore $target. Backup folder is $backup."
        }
    }
    throw $failure
}

Write-Output "VR profile updated. Backup folder: $backup"
