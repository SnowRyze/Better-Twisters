# Builds out\wind-breaks-debris-<version>.zip: plugins/wind_breaks_debris.dll and pdmod.json, ready for
# LocalState\pdnet\mods (copy it there) or a GitHub release. Needs Visual Studio's C++ tools.
#   powershell -File build.ps1
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$out = Join-Path $root 'out'
$work = Join-Path $out 'build'
New-Item -ItemType Directory -Force $work | Out-Null

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw "Visual Studio's C++ tools weren't found." }
foreach ($line in (cmd /c "`"$vs\VC\Auxiliary\Build\vcvarsall.bat`" x64 >nul 2>&1 && set")) { if ($line -match '^([^=]+)=(.*)$') { Set-Item "env:$($Matches[1])" $Matches[2] } }

$dll = 'wind_breaks_debris.dll'
Push-Location $work
try {
    & cl.exe /nologo /LD /MT /O2 /W4 /WX (Join-Path $root 'src\wind_breaks_debris.c') /Fe$dll /link /NOIMPLIB /NOEXP
    if ($LASTEXITCODE) { throw "$dll failed to build." }
}
finally { Pop-Location }

$manifest = Get-Content (Join-Path $root 'pdmod.json') -Raw | ConvertFrom-Json
$zipName = "$($manifest.id)-$($manifest.version).zip"
$zipPath = Join-Path $out $zipName
if (Test-Path $zipPath) { Remove-Item $zipPath -Force }
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$zip = [IO.Compression.ZipFile]::Open($zipPath, 'Create')
try {
    [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, (Join-Path $work $dll), "plugins/$dll")
    [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, (Join-Path $root 'pdmod.json'), 'pdmod.json')
}
finally { $zip.Dispose() }

$hash = (Get-FileHash $zipPath -Algorithm SHA256).Hash.ToLower()
Write-Host $zipPath
Write-Host "sha256 $zipName $hash"
