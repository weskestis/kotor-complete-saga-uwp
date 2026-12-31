$ErrorActionPreference='Stop'
$dir=Join-Path ([IO.Path]::GetTempPath()) ('k1-cpu-'+[guid]::NewGuid().ToString('N'))
New-Item -Path $dir -ItemType Directory | Out-Null
Push-Location $dir
try {
    $sources=@(Get-ChildItem "$PSScriptRoot\core\*.cpp", "$PSScriptRoot\tests\*.cpp" | ForEach-Object { $_.FullName })
    $zlib="$PSScriptRoot\deps\zlib"
    $zs=@('inflate','inffast','inftrees','zutil','crc32','adler32') | ForEach-Object { "$zlib\$_.c" }
    & cl.exe /nologo /O2 /c /D_CRT_SECURE_NO_WARNINGS /W1 @zs
    if($LASTEXITCODE){throw 'zlib build failed'}
    $zobj=@(Get-ChildItem '*.obj' | ForEach-Object { $_.FullName })
    & cl.exe /nologo /EHsc /std:c++20 /W4 /utf-8 /O2 /DNOMINMAX "/I$PSScriptRoot\core" "/I$zlib" @sources @zobj /Fe:core-tests.exe
    if($LASTEXITCODE){throw 'CPU compilation failed'}
    & .\core-tests.exe
    if($LASTEXITCODE){throw 'CPU verification failed'}
} finally {
    Pop-Location
    Remove-Item $dir -Recurse -Force
}
