# SPDX-License-Identifier: GPL-3.0-or-later
# Build the PC runtime without any KOTOR binaries or data on the build server.
[CmdletBinding()]
param([string]$WinePath = '', [string]$SourcePath = '')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$out = Join-Path $root 'appx-output'
$work = Join-Path ([IO.Path]::GetTempPath()) ('k1-' + [guid]::NewGuid().ToString('N').Substring(0,8))
New-Item -ItemType Directory -Path $out,$work -Force | Out-Null
$pin = '5514667573e8a9f370fbe9c542ab5c682c5f5200'
$cert = $null
$script = Join-Path $PSScriptRoot 'prepare-k1.py'
function Invoke-Checked([string]$program,[string[]]$arguments) {
    & $program @arguments
    if ($LASTEXITCODE -ne 0) { throw "$program failed, exit $LASTEXITCODE" }
}
Start-Transcript -Path (Join-Path $out 'build-transcript.txt') -Force | Out-Null
try {
    if (!$SourcePath) {
        $SourcePath = Join-Path $work 'src'
        Invoke-Checked git @('init', '-q', $SourcePath)
        Invoke-Checked git @('-C', $SourcePath, 'fetch', '--no-tags', '--depth=1',
                             'https://github.com/worleydl/Boxedwine-uwp.git', $pin)
        Invoke-Checked git @('-C', $SourcePath, 'checkout', '-q', '--detach', 'FETCH_HEAD')
    }
    $SourcePath = (Resolve-Path -LiteralPath $SourcePath).Path
    if ((& git -C $SourcePath rev-parse HEAD) -ne $pin) { throw 'Incorrect Boxedwine revision' }
    $wine = @()
    if ($WinePath) { $wine = @('--wine', (Resolve-Path -LiteralPath $WinePath).Path) }
    Invoke-Checked python (@($script, $SourcePath) + $wine)
    $base = Join-Path $SourcePath 'project\msvc\BoxedWine'
    $app = Join-Path $base 'uwp'
    $kits = "${env:ProgramFiles(x86)}\Windows Kits\10"
    $sdk = '10.0.22621.0'
    $dxil = @("$kits\Redist\D3D\x64\dxil.dll", "$kits\Redist\$sdk\D3D\x64\dxil.dll",
              "$kits\bin\$sdk\x64\dxil.dll") | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
    if (!$dxil) { throw 'Missing DXIL redistributable for Mesa' }
    Copy-Item -LiteralPath $dxil -Destination "$app\dxil.dll" -Force
    $fxc = "$kits\bin\$sdk\x64\fxc.exe"
    $source = Join-Path $SourcePath 'pc'
    foreach ($target in 'vs','ps') {
        $name = $target.ToUpperInvariant()
        Invoke-Checked $fxc @('/nologo','/Ges','/O3','/T',("${target}_5_0"),'/E',("${name}Main"),
                             '/Vn',("k1$name"),'/Fh',"$source\k1_${target}.inc","$source\k1_remaster.hlsl")
    }
    $where = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $where -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1
    if (!$vs) { throw 'Windows C++ environment missing' }
    $check = Join-Path $work 'test-dx.cmd'
    @"
@echo off
call "$vs\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 31
cd /d "$source" || exit /b 32
cl.exe /nologo /EHsc /O2 /std:c++17 /DK1_TEST_DX k1_dx11.cpp /Fe:k1test.exe || exit /b 33
k1test.exe
exit /b %errorlevel%
"@ | Set-Content -Encoding Ascii -Path $check
    Invoke-Checked $check @()
    $ms = Get-Command msbuild.exe -ErrorAction SilentlyContinue
    if ($ms) { $build = $ms.Source }
    else {
        $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
        $build = & $vswhere -latest -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\MSBuild.exe' | Select-Object -First 1
    }
    if (!$build) { throw 'MSBuild not found' }
    $solutionDir = $base.Replace('\','/') + '/'
    $common = @('/m:2','/nologo','/v:minimal','/p:Configuration=Release','/p:Platform=x64',
                "/p:SolutionDir=$solutionDir","/p:WindowsTargetPlatformVersion=$sdk",
                '/p:PreferredToolArchitecture=x64','/p:UseMultiToolTask=false')
    # These projects have no explicit project dependencies upstream. Compile in order.
    foreach ($name in 'libuwp','BoxedWine') {
        $dir = "$solutionDir" + 'x64/Release/'
        if ($name -eq 'libuwp') { $dir += 'libuwp/' }
        $opts = @("$base\$name\$name.vcxproj") + $common +
                @("/p:OutDir=$dir", '/p:GenerateAppxPackageOnBuild=false', "/bl:$out\$name.binlog")
        Invoke-Checked $build $opts
        # VS can append another project directory to OutDir for UWP libraries.
        foreach ($ext in $(if ($name -eq 'libuwp') { 'lib','dll' } else { 'lib' })) {
            $filename = "$name.$ext"
            $produced = @(Get-ChildItem -LiteralPath $dir -Filter $filename -File -Recurse)
            if ($produced.Count -ne 1) { throw "Expected exactly one $filename under $dir" }
            $dest = Join-Path $dir $filename
            if ($ext -eq 'dll') { $dest = Join-Path $app $filename }
            if ([IO.Path]::GetFullPath($dest) -ne $produced[0].FullName) {
                Copy-Item -LiteralPath $produced[0].FullName -Destination $dest -Force
            }
        }
    }
    $cert = New-SelfSignedCertificate -Subject 'CN=KotorSagaDev' -Type CodeSigningCert `
        -CertStoreLocation 'Cert:\CurrentUser\My' -KeyAlgorithm RSA -KeyLength 2048 `
        -HashAlgorithm SHA256 -NotAfter (Get-Date).AddDays(60)
    Export-Certificate -Cert $cert -FilePath "$out\KotorSagaDev-PUBLIC.cer" | Out-Null
    $packageDir = $work.Replace('\','/') + '/package/'
    $opts = @("$app\uwp.vcxproj") + $common +
            @('/p:AppxBundle=Never','/p:GenerateAppxPackageOnBuild=true','/p:UapAppxPackageBuildMode=SideloadOnly',
              "/p:AppxPackageDir=$packageDir", '/p:AppxPackageSigningEnabled=true',
              "/p:PackageCertificateThumbprint=$($cert.Thumbprint)", "/bl:$out\msbuild.binlog")
    Invoke-Checked $build $opts
    $package = @(Get-ChildItem -LiteralPath $packageDir -Recurse -File | Where-Object {
        $_.Extension -in @('.msix','.appx') -and $_.Name -notlike 'Microsoft.*'
    })
    if ($package.Count -ne 1) { throw 'Expected exactly one x64 package' }
    $dep = Get-ChildItem -LiteralPath $packageDir -Recurse -File -Filter 'Microsoft.VCLibs.x64.14.00.appx' | Select-Object -First 1
    if (!$dep) { throw 'Missing x64 VCLibs' }
    Invoke-Checked python (@($script, $package[0].FullName, '--verify') + $wine)
    Copy-Item -LiteralPath $dep.FullName -Destination $out
    Copy-Item -LiteralPath $package[0].FullName -Destination "$out\KotorSagaUWP_0.2.7.0_x64.msix"
} finally {
    if ($cert) { Remove-Item -Path "Cert:\CurrentUser\My\$($cert.Thumbprint)" -Force }
    Stop-Transcript | Out-Null
    Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
}
