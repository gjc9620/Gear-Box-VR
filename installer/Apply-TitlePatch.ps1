param(
    [Parameter(Mandatory=$true)][string]$Original,
    [Parameter(Mandatory=$true)][string]$Output,
    [Parameter(Mandatory=$true)][ValidateSet('2','3','j')][string]$Title
)
$ErrorActionPreference = 'Stop'
$Original = (Resolve-Path -LiteralPath $Original).ProviderPath
$Output = [IO.Path]::GetFullPath($Output)
if ($Original -eq $Output) { throw 'The patched port needs its own profile.' }
$spec = Get-Content -LiteralPath (Join-Path $PSScriptRoot "patches/gow$Title.json") -Raw | ConvertFrom-Json
$sha = [Security.Cryptography.SHA256]::Create()
try {
    $bytes = [IO.File]::ReadAllBytes($Original)
    $hash = [BitConverter]::ToString($sha.ComputeHash($bytes)).Replace('-','')
    if ($hash -ne $spec.inputSha256) { throw "Unsupported executable for patch gow$Title." }
    [Array]::Resize([ref]$bytes, [int]$spec.length)
    foreach ($edit in $spec.edits) {
        for ($i=0; $i -lt $edit.hex.Length; $i+=2) {
            $bytes[[int]$edit.offset + [int]($i/2)] = [Convert]::ToByte($edit.hex.Substring($i,2),16)
        }
    }
    $hash = [BitConverter]::ToString($sha.ComputeHash($bytes)).Replace('-','')
    if ($hash -ne $spec.outputSha256) { throw "Patch verification failed for gow$Title." }
    $temp = "$Output.$PID.tmp"
    try {
        [IO.File]::WriteAllBytes($temp,$bytes)
        if ([IO.File]::Exists($Output)) {
            [IO.File]::Replace($temp,$Output,[System.Management.Automation.Language.NullString]::Value)
        }
        else { [IO.File]::Move($temp,$Output) }
    } finally { if ([IO.File]::Exists($temp)) { [IO.File]::Delete($temp) } }
} finally { $sha.Dispose() }
