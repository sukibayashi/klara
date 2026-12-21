$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$url = "https://github.com/Rikorose/DeepFilterNet/releases/download/v0.5.6/deep_filter_ladspa-0.5.6-x86_64-pc-windows-msvc.dll"
$out = Join-Path $root "deep_filter_ladspa.dll"

if (Test-Path $out) {
    Write-Host "deep_filter_ladspa.dll already exists at $out"
    exit 0
}

Write-Host "Downloading DeepFilterNet3 v0.5.6 (Windows x64 LADSPA DLL, ~48.3 MB)..."
Invoke-WebRequest -Uri $url -OutFile $out -TimeoutSec 180
Write-Host "Downloaded successfully to: $out"
