# SPDX-License-Identifier: GPL-3.0-or-later
# Render the original built-in scene using the exact shaders in the signed package.
[CmdletBinding()]
param([string]$PackageDir = '')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (!$PackageDir) { $PackageDir = Join-Path $root 'appx-output' }
$package = Get-ChildItem -LiteralPath $PackageDir -Recurse -File -Filter 'KotorSagaUWP_*_x64.msix' |
    Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 1
if (!$package) { throw 'Could not locate the built x64 MSIX for the room test.' }
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Visual Studio x64 compiler missing.' }
$devcmd = Join-Path $vs 'Common7\Tools\VsDevCmd.bat'
$work = Join-Path ([IO.Path]::GetTempPath()) ('saga-smoke-' + [guid]::NewGuid().ToString('N'))
$out = Join-Path $root 'smoke-output'
New-Item -ItemType Directory -Path $out -Force | Out-Null
New-Item -ItemType Directory -Path $work | Out-Null
try {
    $archive = [IO.Compression.ZipFile]::OpenRead($package.FullName)
    try {
        foreach ($name in 'RoomVS.cso','RoomPS.cso') {
            $entry = $archive.GetEntry($name)
            if (!$entry) { throw "Missing packaged shader $name" }
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, (Join-Path $work $name))
        }
    } finally { $archive.Dispose() }

    $src = Join-Path $root 'src'
    $xbox = Join-Path $root 'xbox\KotorSagaUWP'
    $script = @"
@echo off
call "$devcmd" -arch=x64 -host_arch=x64 -no_logo
if errorlevel 1 exit /b 1
cd /d "$work"
cl.exe /nologo /std:c++17 /EHsc /O2 /W4 /DNOMINMAX /DSAGA_ROOM_SMOKE /I"$src" /I"$xbox" "$root\tests\RoomSmoke.cpp" "$src\Deck.cpp" "$src\RoomWalk.cpp" "$xbox\RoomRenderer.cpp" /FeRoomSmoke.exe /link d3d11.lib windowscodecs.lib ole32.lib
if errorlevel 1 exit /b 1
RoomSmoke.exe
if errorlevel 1 exit /b 1
cl.exe /nologo /std:c++17 /permissive- /EHsc /O2 /W4 /DNOMINMAX /DSAGA_USB_SMOKE /I"$src" /I"$xbox" "$root\tests\StorageSmoke.cpp" "$xbox\UsbFiles.cpp" "$src\GameFiles.cpp" "$src\RoomZip.cpp" "$src\TextureLibrary.cpp" "$src\TexturePack.cpp" "$src\TextureDecoder.cpp" /FeStorageSmoke.exe /link windowsapp.lib
if errorlevel 1 exit /b 1
StorageSmoke.exe
if errorlevel 1 exit /b 1
cl.exe /nologo /std:c++17 /EHsc /O2 /W4 /DNOMINMAX /I"$src" /I"$xbox" "$root\tests\MovieSmoke.cpp" "$xbox\StoryMovie.cpp" /FeMovieSmoke.exe /link d3d11.lib d2d1.lib windowscodecs.lib xaudio2.lib ole32.lib
if errorlevel 1 exit /b 1
MovieSmoke.exe
if errorlevel 1 exit /b 1
cl.exe /nologo /std:c++17 /EHsc /O2 /W4 /DNOMINMAX /I"$src" "$root\tests\RoomZipTests.cpp" "$src\RoomZip.cpp" "$src\GameFiles.cpp" /FeRoomZipTests.exe
if errorlevel 1 exit /b 1
RoomZipTests.exe
exit /b %errorlevel%
"@
    $script | Set-Content -LiteralPath (Join-Path $work 'run.cmd') -Encoding ascii
    Push-Location -LiteralPath $work
    try {
        & $env:ComSpec /d /c run.cmd
        if ($LASTEXITCODE -ne 0) { throw "Room or storage smoke test failed ($LASTEXITCODE)." }
    } finally { Pop-Location }
} finally {
    # Only export known screenshots. Executables, CSOs and build files stay temporary.
    foreach ($frame in 'spawn.png','rear.png','hologram.png') {
        $path = Join-Path $work $frame
        if (Test-Path -LiteralPath $path) { Copy-Item -LiteralPath $path -Destination $out -Force }
    }
    Remove-Item -LiteralPath $work -Recurse -Force
}
