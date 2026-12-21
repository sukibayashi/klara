$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$vcvars = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"

if (-not (Test-Path $vcvars)) {
    throw "Could not find Visual Studio 2022 vcvars64.bat at $vcvars"
}

$buildDir = Join-Path $root "build"
$cmd = "`"$vcvars`" >nul && cmake -S `"$root`" -B `"$buildDir`" -G `"Visual Studio 17 2022`" -A x64 && cmake --build `"$buildDir`" --config Release"
Write-Host "Building Klara (Release x64)..."
cmd /c $cmd
if ($LASTEXITCODE -ne 0) {
    throw "Build failed with exit code $LASTEXITCODE"
}

$exe = Join-Path $buildDir "Release\Klara.exe"
$rootExe = Join-Path $root "Klara.exe"
Copy-Item -Path $exe -Destination $rootExe -Force

$apoDll = Join-Path $buildDir "Release\KlaraAPO.dll"
$rootApoDll = Join-Path $root "KlaraAPO.dll"
Copy-Item -Path $apoDll -Destination $rootApoDll -Force

Write-Host "Build succeeded: $rootExe + $rootApoDll"
