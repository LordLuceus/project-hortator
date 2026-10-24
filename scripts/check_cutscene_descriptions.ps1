# Check bundled description registration, not movie timing or final ZIP contents.
# The resource list currently uses literal paths; this deliberately checks that
# contract rather than interpreting arbitrary CMake expressions.
param([string]$SourceRoot = (Split-Path $PSScriptRoot -Parent))
$ErrorActionPreference = 'Stop'
$SourceRoot = [IO.Path]::GetFullPath($SourceRoot)
$data = Join-Path $SourceRoot 'files/data-mw'
$cmake = Get-Content -Raw -Encoding UTF8 (Join-Path $data 'CMakeLists.txt')
$block = [regex]::Match($cmake, '(?ms)set\(BUILTIN_DATA_MW_FILES\s+(.*?)^\)')
if (-not $block.Success) { throw 'Cannot find the literal BUILTIN_DATA_MW_FILES list' }
$body = [regex]::Replace($block.Groups[1].Value, '(?m)#.*$', '')
$listed = @($body -split '\s+' | Where-Object { $_ -match '^video/\S+\.ad\.srt$' })
$files = @(Get-ChildItem -LiteralPath (Join-Path $data 'video') -Filter '*.ad.srt' -File -Recurse)
if (-not $files.Count) { throw 'No bundled cutscene descriptions found; registration check would be empty' }
$actual = @($files | ForEach-Object {
    'video/' + $_.FullName.Substring((Join-Path $data 'video').Length).TrimStart('\', '/').Replace('\', '/')
})
$problems = @()
foreach ($path in $actual) {
    if ($listed -cnotcontains $path) { $problems += "Unregistered cutscene description: $path" }
}
foreach ($path in $listed) {
    if ($actual -cnotcontains $path) { $problems += "Missing cutscene description: $path" }
}
if ($problems.Count) {
    $problems | ForEach-Object { Write-Output "  - $_" }
    exit 1
}
Write-Output "  cutscene description registration passed: $($files.Count) files"
