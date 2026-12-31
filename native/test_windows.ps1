$ErrorActionPreference='Stop'
$dir=Join-Path ([IO.Path]::GetTempPath()) ('k1-cpu-'+[guid]::NewGuid().ToString('N'))
New-Item -Path $dir -ItemType Directory | Out-Null
Push-Location $dir
try {
    $sources=@(Get-ChildItem "$PSScriptRoot\core\*.cpp", "$PSScriptRoot\tests\*.cpp" | ForEach-Object { $_.FullName })
    & cl.exe /nologo /EHsc /std:c++20 /W4 /utf-8 /O2 /DNOMINMAX "/I$PSScriptRoot\core" @sources /Fe:core-tests.exe
    if($LASTEXITCODE){throw 'CPU compilation failed'}
    & .\core-tests.exe
    if($LASTEXITCODE){throw 'CPU verification failed'}
} finally {
    Pop-Location
    Remove-Item $dir -Recurse -Force
}
