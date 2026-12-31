# Isolated x64 shader check on Microsoft's D3D11 software rasterizer.
# No installation, certificate, media decoder build or private data required.
$ErrorActionPreference = 'Stop'
$work = Join-Path ([IO.Path]::GetTempPath()) ('K1D3D-' + [guid]::NewGuid().ToString('N'))
$source = $PSScriptRoot
$pf = [Environment]::GetFolderPath('ProgramFilesX86')
$tools = "$pf\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $tools -latest -products '*' -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Visual Studio 2022 C++ x64 tools not found.' }
& "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
$fxc = "$pf\Windows Kits\10\bin\10.0.22621.0\x64\fxc.exe"
if (!(Test-Path -LiteralPath $fxc)) { $fxc = (Get-Command fxc.exe -ErrorAction Stop).Source }
New-Item -ItemType Directory -Path $work | Out-Null
Push-Location -LiteralPath $work
try {
    foreach ($shader in @('RoomMeshVS','RoomMeshPS','RoomLightVS','RoomLightPS')) {
        $profile = if ($shader.EndsWith('VS')) { 'vs_5_0' } else { 'ps_5_0' }
        & $fxc /nologo /O3 /T $profile /E main /I $source /Fo "$work\$shader.cso" "$source\$shader.hlsl"
        if ($LASTEXITCODE) { throw "Failed to compile $shader" }
    }
    & cl.exe /nologo /EHsc /std:c++20 /W4 /O2 /DNOMINMAX "/I$source\..\core" "$source\RoomSmoke.cpp" "$source\RoomView.cpp" /Fe:RoomSmoke.exe /link d3d11.lib
    if ($LASTEXITCODE) { throw 'Cannot compile the native graphics test.' }
    & "$work\RoomSmoke.exe" $work
    if ($LASTEXITCODE) { throw 'Direct3D verification failed.' }
} finally {
    Pop-Location
    Remove-Item -LiteralPath $work -Recurse -Force
}
