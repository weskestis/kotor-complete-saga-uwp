# Invoke with PowerShell on Windows and VS 2022 C++ UWP tools.
[CmdletBinding()]
param([string]$Output = (Join-Path $PSScriptRoot 'dist'))
$ErrorActionPreference = 'Stop'
$Output = [IO.Path]::GetFullPath($Output)
$work = Join-Path ([IO.Path]::GetTempPath()) ('K1Build-' + [guid]::NewGuid().ToString('N'))
$cert = $null
$project = Join-Path $PSScriptRoot 'K1NativeLab.vcxproj'
[xml]$manifest = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'Package.appxmanifest')
$version = $manifest.Package.Identity.Version
$publisher = $manifest.Package.Identity.Publisher
$ms = Get-Command msbuild.exe -ErrorAction SilentlyContinue
if ($ms) {
    $msbuild = $ms.Source
} else {
    $where = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $msbuild = & $where -latest -products '*' -version '[17.0,18.0)' -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\MSBuild.exe' | Select-Object -First 1
}
if (!$msbuild) { throw 'Install Visual Studio 2022 with C++ for UWP and SDK 10.0.22621.0.' }
$sdk = "${env:ProgramFiles(x86)}\Windows Kits\10\bin\10.0.22621.0\x64"
if (!(Test-Path "$sdk\makeappx.exe")) { throw 'Windows SDK 10.0.22621.0 is missing.' }
New-Item -Path $work -ItemType Directory | Out-Null
try {
    # Windows PowerShell includes the desktop System.Drawing implementation.
    & powershell.exe -NoProfile -NonInteractive -File (Join-Path $PSScriptRoot 'tiles.ps1')
    if ($LASTEXITCODE) { throw 'Could not generate the UWP tile images.' }
    Copy-Item -LiteralPath "$PSScriptRoot\..\NOTICE-reconstruction.txt" -Destination "$PSScriptRoot\Assets" -Force
    Copy-Item -LiteralPath "$PSScriptRoot\..\deps\media\COPYING.LGPLv2.1" -Destination "$PSScriptRoot\Assets\FFmpeg-LGPL.txt" -Force
    Copy-Item -LiteralPath "$PSScriptRoot\..\NOTICE-media.txt" -Destination "$PSScriptRoot\Assets" -Force
    $cert = New-SelfSignedCertificate -Subject $publisher -Type CodeSigningCert `
        -CertStoreLocation 'Cert:\CurrentUser\My' -KeyAlgorithm RSA -KeyLength 2048 `
        -HashAlgorithm SHA256 -NotAfter (Get-Date).AddDays(60) -KeyExportPolicy NonExportable
    $public = Join-Path $work 'K1NativeLabDev.cer'
    Export-Certificate -Cert $cert -Type CERT -FilePath $public | Out-Null
    $pkg = $work.Replace('\','/') + '/package/'
    $options = @(
        '/nologo', '/v:minimal', '/m:2', '/t:Rebuild',
        '/p:Configuration=Release', '/p:Platform=x64', '/p:PreferredToolArchitecture=x64',
        '/p:AppxBundle=Never', '/p:GenerateAppxPackageOnBuild=true',
        '/p:UapAppxPackageBuildMode=SideloadOnly', "/p:AppxPackageDir=$pkg",
        '/p:AppxPackageSigningEnabled=true', "/p:PackageCertificateThumbprint=$($cert.Thumbprint)"
    )
    & $msbuild $project @options
    if ($LASTEXITCODE) { throw "K1 UWP x64 compilation or signing failed ($LASTEXITCODE)." }
    $packages = @(Get-ChildItem -LiteralPath $pkg -File -Recurse | Where-Object {
        $_.Extension -in @('.appx', '.msix') -and $_.Name -notlike 'Microsoft.*'
    })
    if ($packages.Count -ne 1) { throw "Expected one app, found $($packages.Count)" }
    $dep = Get-ChildItem -LiteralPath $pkg -File -Recurse -Filter 'Microsoft.VCLibs.x64.14.00.appx' | Select-Object -First 1
    if (!$dep) { throw 'Install the VS 2022 C++ UWP tools including VCLibs x64.' }
    $msix = Join-Path $work "K1NativeLab_${version}_x64.msix"
    Copy-Item -LiteralPath $packages[0].FullName -Destination $msix
    & "$sdk\makeappx.exe" unpack /p $msix /d "$work\unpacked" /o
    if ($LASTEXITCODE) { throw 'SDK could not unpack the signed MSIX.' }
    # Authenticate both embedded signatures without installing a temporary
    # developer root in the runner's trust store. The console checks trust.
    Add-Type -AssemblyName System.Security.Cryptography.Pkcs
    foreach ($package in @($msix,$dep.FullName)) {
        $archive = [IO.Compression.ZipFile]::OpenRead($package)
        try {
            $entry = $archive.GetEntry('AppxSignature.p7x')
            if (!$entry) { throw 'Missing signature file' }
            $stream = $entry.Open()
            $sig = [IO.MemoryStream]::new()
            try {
                $stream.CopyTo($sig)
                $bytes = $sig.ToArray()
            } finally { $sig.Dispose(); $stream.Dispose() }
        } finally { $archive.Dispose() }
        if ($bytes.Length -lt 5 -or [Text.Encoding]::ASCII.GetString($bytes,0,4) -ne 'PKCX') {
            throw 'Invalid signature file'
        }
        $signed = [System.Security.Cryptography.Pkcs.SignedCms]::new()
        $signed.Decode([byte[]]($bytes[4..($bytes.Length-1)]))
        if ($signed.SignerInfos.Count -lt 1) { throw 'Missing package signer' }
        $signed.CheckSignature($true)
        if ($package -eq $msix -and $signed.SignerInfos[0].Certificate.Thumbprint -ne $cert.Thumbprint) {
            throw 'Unexpected application signer'
        }
        Write-Host "Verified embedded signature in $([IO.Path]::GetFileName($package))"
    }
    & python (Join-Path $PSScriptRoot 'verify.py') $msix $dep.FullName $public
    if ($LASTEXITCODE) { throw 'Packaged application validation failed.' }
    # Run the same renderer and packaged shaders on WARP without a game installation.
    # Keep the test executable, synthetic geometry and object files off the package.
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -products '*' -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$vs) { throw 'Visual Studio 2022 x64 C++ tools not found.' }
    & "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
    Push-Location -LiteralPath $work
    try {
        & cl.exe /nologo /EHsc /O2 /W4 /std:c++20 /DNOMINMAX "/I$PSScriptRoot\..\core" `
            "$PSScriptRoot\RoomSmoke.cpp" "$PSScriptRoot\RoomView.cpp" /Fe:RoomSmoke.exe /link d3d11.lib
        if ($LASTEXITCODE) { throw 'D3D11 room test compilation failed.' }
        & "$work\RoomSmoke.exe" "$work\unpacked"
        if ($LASTEXITCODE) { throw 'Packaged room shader test failed.' }
    } finally { Pop-Location }
    New-Item -Path $Output -ItemType Directory -Force | Out-Null
    Copy-Item -LiteralPath $msix,$dep.FullName,$public -Destination $Output -Force
    Copy-Item -LiteralPath "$PSScriptRoot\..\XBOX.txt" -Destination $Output -Force
    Write-Host "K1 Native Lab $version packaged in $Output"
} finally {
    if ($cert) { Remove-Item -LiteralPath "Cert:\CurrentUser\My\$($cert.Thumbprint)" -DeleteKey -Force }
    Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
}
