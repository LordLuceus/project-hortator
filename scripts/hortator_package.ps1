# Called after a successful build by package_beta.bat or build_patch.bat.
param(
    [Parameter(Mandatory)][ValidateSet('Beta', 'Patch')][string]$Kind
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$root = Split-Path -Parent $PSScriptRoot
$source = Join-Path $root 'MSVC2022_64\RelWithDebInfo'
$outputDir = $env:HORTATOR_PACKAGE_DIR
if (!$outputDir) { $outputDir = [Environment]::GetFolderPath('MyDocuments') }
$outputDir = [IO.Directory]::CreateDirectory([IO.Path]::GetFullPath($outputDir)).FullName
$name = "Project-Hortator-$Kind-$(Get-Date -Format yyyy-MM-dd)"
$zip = Join-Path $outputDir "$name.zip"
if (Test-Path -LiteralPath $zip) { throw "Archive already exists: $zip. Move it or set HORTATOR_PACKAGE_DIR." }

# Copy only runtime files. Never follow junctions out of the build tree.
function Copy-RuntimeTree($From, $To, $Extensions) {
    $item = Get-Item -LiteralPath $From -Force
    if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Unexpected link: $From" }
    [IO.Directory]::CreateDirectory($To) | Out-Null
    foreach ($child in Get-ChildItem -LiteralPath $From) {
        if ($child.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Unexpected link: $child" }
        if ($child.PSIsContainer) {
            Copy-RuntimeTree $child.FullName (Join-Path $To $child.Name) $Extensions
        } elseif ($child.Extension -in $Extensions -or $child.Name -in 'version','defaultfilters') {
            Copy-Item -LiteralPath $child.FullName -Destination $To
        }
    }
}

$work = Join-Path ([IO.Path]::GetTempPath()) "hortator-$([guid]::NewGuid())"
$stage = Join-Path $work $name
New-Item -ItemType Directory -Path $stage | Out-Null
try {
    Copy-Item -LiteralPath (Join-Path $source 'openmw.exe') -Destination $stage
    if ($Kind -eq 'Beta') {
        $files = 'esmtool.exe','openmw-launcher.exe','openmw-wizard.exe','openmw-iniimporter.exe',
            'openmw-navmeshtool.exe','openmw-cs.exe','defaults.bin','defaults-cs.bin','gamecontrollerdb.txt'
        foreach ($file in $files) {
            Copy-Item -LiteralPath (Join-Path $source $file) -Destination $stage
        }
        Copy-Item -LiteralPath (Join-Path $root 'files\openmw.cfg.local') -Destination (Join-Path $stage 'openmw.cfg')
        Copy-Item -LiteralPath (Join-Path $root 'LICENSE') -Destination (Join-Path $stage 'LICENSE.txt')
        Get-ChildItem -LiteralPath $source -File -Filter '*.dll' | Copy-Item -Destination $stage
        $plugins = Get-ChildItem -LiteralPath $source -Directory -Filter 'osgPlugins-*'
        if (!$plugins) { throw 'Missing OpenSceneGraph plugins' }
        foreach ($dir in @('iconengines','imageformats','platforms','styles') + $plugins.Name) {
            Copy-RuntimeTree (Join-Path $source $dir) (Join-Path $stage $dir) @('.dll')
        }
        $extensions = '.comp','.dds','.doclua','.frag','.glsl','.layout','.lua','.md','.omwfont',
            '.omwfx','.omwscripts','.png','.qm','.skin','.srt','.ttf','.txt','.vert','.wav','.xml','.yaml'
        Copy-RuntimeTree (Join-Path $source 'resources') (Join-Path $stage 'resources') $extensions
        Push-Location -LiteralPath $stage
        try {
            $version = & '.\openmw.exe' --version 2>&1 | Out-String
            if ($LASTEXITCODE -ne 0 -or $version -notmatch 'OpenMW') { throw "Smoke test failed: $version" }
        } finally { Pop-Location }
    }

    & "$PSScriptRoot\build_docs.ps1" -OutputDir $stage -Check
    if ($LASTEXITCODE -ne 0) { throw 'Documentation checks failed' }

    # Betas extract into a named folder. Patches extract directly over an installation.
    $archive = Join-Path $work 'package.zip'
    [IO.Compression.ZipFile]::CreateFromDirectory($stage, $archive, 'Optimal', ($Kind -eq 'Beta'))
    [IO.File]::Copy($archive, $zip, $false)
    Write-Host "Created $zip"
} finally {
    Remove-Item -LiteralPath $work -Recurse -Force
}
