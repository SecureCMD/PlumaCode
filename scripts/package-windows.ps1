# SPDX-License-Identifier: MIT
# Copyright (c) 2026 SECURE CODE METADYNAMICS SL
#
# Builds the Windows packages (WIN-01): a portable .zip and an installer made with Inno Setup.
#
# Usage: scripts\package-windows.ps1 [-Qt C:\Qt\6.8.3\msvc2022_64] [-InnoSetup path\to\ISCC.exe]
#            [-Agents path\to\agents]
#
# -Agents: a folder with the remote agents (plumacode-agent-<os>-<arch>, made by
# scripts/build-agent.sh), copied to an "agents" folder next to PlumaCode.exe. Without it the
# app cannot open folders on servers.
#
# Needs Visual Studio 2022 (C++), CMake and Qt for MSVC ($env:QT_ROOT_DIR or -Qt). Inno Setup 6
# is looked up in Program Files; without it only the .zip is made. Not signed yet: SmartScreen
# shows "unknown publisher" the first time.
# Result: build\dist-windows\PlumaCode-<version>-Windows-x64.zip and -Setup.exe

param(
    [string]$Qt = $env:QT_ROOT_DIR,
    [string]$InnoSetup = "",
    [string]$Agents = ""
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

$root = Split-Path -Parent $PSScriptRoot
if (-not $Qt -or -not (Test-Path "$Qt\bin\windeployqt.exe")) {
    throw "Qt for MSVC not found; pass -Qt C:\Qt\6.x\msvc2022_64 or set QT_ROOT_DIR."
}
$version = (Select-String -Path "$root\CMakeLists.txt" -Pattern '^\s*VERSION ([0-9.]+)' |
            Select-Object -First 1).Matches[0].Groups[1].Value
$dist = "$root\build\dist-windows"
$build = "$dist\build"
$stage = "$dist\PlumaCode"
New-Item -ItemType Directory -Force -Path $dist | Out-Null

function Invoke-Checked {
    & $args[0] $args[1..($args.Length - 1)]
    if ($LASTEXITCODE -ne 0) { throw "$($args[0]) failed with exit code $LASTEXITCODE" }
}

Write-Host "==> Building PlumaCode $version"
Invoke-Checked cmake -S $root -B $build -G "Visual Studio 17 2022" -A x64 `
    "-DCMAKE_PREFIX_PATH=$Qt" -DPLUMACODE_BUILD_TESTS=OFF -DPLUMACODE_BUILD_TOOLS=OFF
Invoke-Checked cmake --build $build --config Release

Write-Host "==> Bundling Qt and the C++ runtime"
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Path $stage | Out-Null
# Qt's project setup puts executables in the build folder's root.
$exe = @("$build\Release\PlumaCode.exe", "$build\src\Release\PlumaCode.exe") |
       Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $exe) { throw "PlumaCode.exe was not built" }
Copy-Item $exe $stage
Invoke-Checked "$Qt\bin\windeployqt.exe" --release --no-translations --no-system-d3d-compiler `
    --no-opengl-sw --no-compiler-runtime "$stage\PlumaCode.exe"
# The Visual C++ runtime next to the app (no vc_redist installer needed).
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$crt = Get-ChildItem "$vs\VC\Redist\MSVC\*\x64\Microsoft.VC14*.CRT" -Directory |
       Sort-Object FullName | Select-Object -Last 1
if (-not $crt) { throw "The Visual C++ runtime was not found under $vs" }
Copy-Item "$($crt.FullName)\*.dll" $stage
Copy-Item "$root\LICENSE", "$root\THIRD_PARTY_LICENSES.md", "$root\resources\fonts\LICENSE-oldschool-pc-fonts.txt" $stage
# R-30: the plumacode command for WSL (a shell script, LF), in bin, which the installer can add to PATH.
New-Item -ItemType Directory -Path "$stage\bin" | Out-Null
Copy-Item "$root\resources\windows\plumacode" "$stage\bin\plumacode"
if ($Agents) {
    $found = @(Get-ChildItem -Path $Agents -Filter "plumacode-agent-*" -File)
    if ($found.Count -eq 0) { throw "No plumacode-agent-* in $Agents" }
    New-Item -ItemType Directory -Path "$stage\agents" | Out-Null
    $found | Copy-Item -Destination "$stage\agents"
    Write-Host "    agents: $($found.Count)"
}

Write-Host "==> Portable .zip"
$zip = "$dist\PlumaCode-$version-Windows-x64.zip"
if (Test-Path $zip) { Remove-Item $zip }
Compress-Archive -Path $stage -DestinationPath $zip

if (-not $InnoSetup) {
    $InnoSetup = @("${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:ProgramFiles\Inno Setup 6\ISCC.exe",
                   "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe") |
                 Where-Object { Test-Path $_ } | Select-Object -First 1
}
if (-not $InnoSetup) {
    Write-Warning "Inno Setup 6 not found: no installer. Install it from https://jrsoftware.org/isinfo.php"
} else {
    Write-Host "==> Installer"
    # The file types PlumaCode offers in "Open with" (Applications\PlumaCode.exe\SupportedTypes),
    # which only lists it there: the installer changes no extension's own key (#228). Programs
    # and scripts Windows runs (.bat, .cmd, .ps1, .js, .py...) are not among them.
    $extensions = ".txt .text .md .markdown .log .csv .tsv .json .jsonc .xml .yaml .yml .toml .ini .cfg .conf .env " +
                  ".c .h .cc .cpp .cxx .hh .hpp .hxx .cs .java .kt .go .rs .swift .rb .php .pl .lua .r .sql " +
                  ".mjs .cjs .ts .tsx .jsx .css .scss .html .htm .vue .svelte .sh .bash .zsh .fish " +
                  ".cmake .mk .gradle .properties .diff .patch .gitignore .gitattributes .editorconfig " +
                  ".xsd .xsl .plist .mts .cts .ipp .m .mm .pyi .ksh .bashrc .zshrc .profile .bash_profile .zprofile"
    # Versions up to 3.14.1 put PlumaCode.File in each one's OpenWithProgids, also for .bat and
    # .cmd, and that made a key of their own in Software\Classes: with no class of its own there,
    # Windows opened .bat files and their shortcuts with PlumaCode. Taken out again (see [Code]).
    $previous = $extensions + " .py .pyw .js .ps1 .psm1 .bat .cmd"
    $lines = foreach ($ext in $extensions.Split(" ", [StringSplitOptions]::RemoveEmptyEntries)) {
        "Root: HKA; Subkey: `"Software\Classes\Applications\PlumaCode.exe\SupportedTypes`"; ValueType: string; ValueName: `"$ext`"; ValueData: `"`""
    }
    $previousList = ($previous.Split(" ", [StringSplitOptions]::RemoveEmptyEntries) -join " ")
    $iss = "$dist\plumacode.iss"
    (Get-Content "$root\resources\windows\plumacode.iss" -Raw).Replace(";@EXTENSIONS@", ($lines -join "`r`n")).Replace("@PREVIOUS_EXTENSIONS@", $previousList) |
        Set-Content -Path $iss -Encoding UTF8
    Invoke-Checked $InnoSetup /Q "/DVersion=$version" "/DSourceDir=$stage" "/DOutputDir=$dist" "/DRoot=$root" $iss
    $setup = "$dist\PlumaCode-$version-Windows-x64-Setup.exe"
    Write-Host ("==> {0} ({1:N1} MB)" -f $setup, ((Get-Item $setup).Length / 1MB))
}
Write-Host ("==> {0} ({1:N1} MB)" -f $zip, ((Get-Item $zip).Length / 1MB))
