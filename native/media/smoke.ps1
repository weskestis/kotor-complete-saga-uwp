$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot\..").Path
$lib="$root\deps\media"
$tmp=Join-Path ([IO.Path]::GetTempPath()) ('k1-codecs-'+[guid]::NewGuid().ToString('N'))
New-Item -Path $tmp -ItemType Directory | Out-Null
$vswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products '*' -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
& "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
Push-Location $tmp
try {
  & cl.exe /nologo /O2 /W3 /EHsc /std:c++20 /MD /DNOMINMAX "/I$lib" "$root\media\Decoder.cpp" "$root\media\DecoderTest.cpp" /Fe:DecoderTest.exe /link "/LIBPATH:$lib" avformat.lib avcodec.lib avutil.lib windowsapp.lib
  if($LASTEXITCODE){throw 'Offline media decode build failed'}
  & .\DecoderTest.exe
  if($LASTEXITCODE){throw 'Offline media decode failed'}
} finally {
  Pop-Location
  Remove-Item $tmp -Recurse -Force
}
