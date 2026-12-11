[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$LauncherRoot,
    [Parameter(Mandatory)][string]$RendererDll,
    [Parameter(Mandatory)][string]$OpenXRLoader,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [ValidatePattern('^\d+\.\d+\.\d+$')][string]$Version = '0.6.2'
)

$ErrorActionPreference = 'Stop'
$utf8 = New-Object System.Text.UTF8Encoding($false)
$repo = Split-Path -Parent $PSScriptRoot
$launcher = (Resolve-Path -LiteralPath $LauncherRoot).ProviderPath
$out = [IO.Path]::GetFullPath($OutputDirectory)
[void][IO.Directory]::CreateDirectory($out)
$out = (Resolve-Path -LiteralPath $out).ProviderPath
$archiveName = "CogBoxVR-$Version-Gears2-Gears3-Judgment-COGBox-0.6.9.zip"
$archivePath = Join-Path $out $archiveName
$sumsPath = Join-Path $out 'SHA256SUMS.txt'
if ((Test-Path -LiteralPath $archivePath) -or (Test-Path -LiteralPath $sumsPath)) {
    throw 'Choose an empty output directory for this player build.'
}
$stage = Join-Path $out ('.player-staging-' + [guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($stage)

function Copy-ReleaseFile([string]$From,[string]$To) {
    if (!(Test-Path -LiteralPath $From -PathType Leaf)) { throw "Required file is missing. $From" }
    $dest = Join-Path $stage $To
    [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($dest))
    [IO.File]::Copy((Resolve-Path -LiteralPath $From).ProviderPath,$dest)
}
try {
    foreach ($leaf in @('Install.cmd','Install.ps1','Apply-TitlePatch.ps1','CogBoxVR.ini')) {
        Copy-ReleaseFile (Join-Path $PSScriptRoot $leaf) $leaf
    }
    foreach ($title in @('2','3','j')) {
        $rel = "patches/gow$title.json"
        Copy-ReleaseFile (Join-Path $PSScriptRoot $rel) $rel
    }
    Copy-ReleaseFile (Join-Path $repo 'docs/PLAYER-GUIDE.txt') 'README.txt'
    Copy-ReleaseFile (Join-Path $repo 'docs/TEST-RESULTS.txt') 'TEST-RESULTS.txt'
    Copy-ReleaseFile (Join-Path $repo 'launcher/launcher-vr-play.patch') 'launcher-vr-play.patch'
    Copy-ReleaseFile (Join-Path $repo 'launcher/LICENSE.txt') 'licenses/COGBox.txt'
    Copy-ReleaseFile (Join-Path $repo 'source/third_party/openxr/LICENSE.txt') 'licenses/OpenXR.txt'
    $binaries = [ordered]@{
        'CogBox.exe' = Join-Path $launcher 'build/CogBox.exe'
        'CogBoxVR.dll' = $RendererDll
        'openxr_loader.dll' = $OpenXRLoader
    }
    $launcherSha = (Get-FileHash -LiteralPath $binaries['CogBox.exe'] -Algorithm SHA256).Hash
    if ($launcherSha -eq 'f01dd5407db6f673a9161785c09cc983777a4046fefc440d7a5cebaae544f1b5') {
        throw 'This player package needs the patched launcher build.'
    }
    foreach ($locale in @('de','es','fr','hu','it','ja','ko','pl','pt-BR','ru','zh-Hans')) {
        $key = "lang/$locale.txt"
        $translation = Join-Path $launcher $key
        $content = [IO.File]::ReadAllText($translation,$utf8)
        foreach ($phrase in @('PLAY VR','VR files are missing for this game.')) {
            $rx = '(?m)^' + [regex]::Escape($phrase) + '[ \t]*=[ \t]*\S[^\r\n]*\r?$'
            if ([regex]::Matches($content,$rx, [Text.RegularExpressions.RegexOptions]::CultureInvariant).Count -ne 1) {
                throw "Expected one translation of '$phrase' in $key."
            }
        }
        $binaries[$key] = $translation
    }
    $hashes = [ordered]@{}
    foreach ($item in $binaries.GetEnumerator()) {
        $rel = "bin/$($item.Key)"
        Copy-ReleaseFile $item.Value $rel
        $hashes[$item.Key] = (Get-FileHash -LiteralPath (Join-Path $stage $rel) -Algorithm SHA256).Hash.ToLowerInvariant()
    }
    [IO.File]::WriteAllText((Join-Path $stage 'runtime-sha256.json'),(($hashes | ConvertTo-Json) + "`n"),$utf8)
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::CreateFromDirectory($stage,$archivePath,[IO.Compression.CompressionLevel]::Optimal,$false)
    $archiveHash = (Get-FileHash -LiteralPath $archivePath -Algorithm SHA256).Hash.ToLowerInvariant()
    [IO.File]::WriteAllText($sumsPath,"$archiveHash  $archiveName`n",$utf8)
    Get-Item -LiteralPath $archivePath,$sumsPath
} finally {
    $checked = (Resolve-Path -LiteralPath $stage).ProviderPath
    $inside = $out.TrimEnd('\','/') + [IO.Path]::DirectorySeparatorChar
    if ($checked.StartsWith($inside,[StringComparison]::OrdinalIgnoreCase) -and
        [IO.Path]::GetFileName($checked) -match '^\.player-staging-[a-f0-9]{32}$') {
        Remove-Item -LiteralPath $checked -Recurse -Force
    }
}
