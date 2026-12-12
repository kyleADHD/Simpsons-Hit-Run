# Builds the high resolution texture pack in one step:
#   1. downloads the Windows build of Real-ESRGAN (about 45 MB) into a cache
#      folder, unless it is already there;
#   2. extracts every texture from the game's art folder;
#   3. upscales them into <game folder>\texturepack.
#
# Usage (from the repository root):
#   powershell -ExecutionPolicy Bypass -File tools\texturepack\build_pack.ps1 -Game <game folder>
#
# The game folder is the one holding SRR2.exe and art\. Needs Python 3 with
# Pillow and NumPy (pip install pillow numpy). Takes a few minutes on a
# recent graphics card. Finished textures are kept, so running it again only
# does what is missing.
param(
    [Parameter(Mandatory = $true)][string]$Game,
    [string]$Cache = (Join-Path $env:LOCALAPPDATA "SRR2-texturepack"),
    [int]$MaxSize = 1024
)
$ErrorActionPreference = "Stop"
$here = $PSScriptRoot
$art = Join-Path $Game "art"
if (-not (Test-Path $art)) { throw "No art folder in $Game" }

$release = "https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0/realesrgan-ncnn-vulkan-20220424-windows.zip"
$sha256 = "ABC02804E17982A3BE33675E4D471E91EA374E65B70167ABC09E31ACB412802D"
$tool = Join-Path $Cache "realesrgan"
$exe = Join-Path $tool "realesrgan-ncnn-vulkan.exe"
if (-not (Test-Path $exe)) {
    New-Item -ItemType Directory -Force $Cache | Out-Null
    $zip = Join-Path $Cache "realesrgan.zip"
    Write-Host "Downloading Real-ESRGAN..."
    Invoke-WebRequest -Uri $release -OutFile $zip -UseBasicParsing
    if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne $sha256) {
        Remove-Item $zip
        throw "Real-ESRGAN download did not match the expected checksum"
    }
    Expand-Archive $zip -DestinationPath $tool -Force
    Remove-Item $zip
}

$originals = Join-Path $Cache "originals"
Write-Host "Extracting textures..."
python (Join-Path $here "extract_textures.py") $art $originals
if ($LASTEXITCODE -ne 0) { throw "Extracting textures failed" }

Write-Host "Upscaling textures..."
python (Join-Path $here "make_pack.py") $originals (Join-Path $Game "texturepack") --upscaler $exe --max-size $MaxSize
if ($LASTEXITCODE -ne 0) { throw "Upscaling textures failed" }
Write-Host "Done. The game uses $(Join-Path $Game 'texturepack') the next time it starts."
