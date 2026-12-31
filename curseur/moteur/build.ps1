$ErrorActionPreference = "Stop"
$projDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$buildDir = Join-Path $projDir "build"
$tmpDir = Join-Path $buildDir "tmp"
New-Item -ItemType Directory -Force -Path $buildDir, $tmpDir | Out-Null

# Locate MSVC vcvars64.bat via vswhere
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat"
if (!(Test-Path $vcvars)) { throw "Could not find vcvars64.bat at $vcvars" }

# Prefer a stable non-14.52 MSVC toolset when multiple toolsets are installed, avoiding
# the MSVC 14.52 (VS 2026) codegen regression that emits unguarded VEX vpxor on non-AVX CPUs (Issue #20).
# Gracefully falls back to VS default when only one toolset is installed (future VS 2027 compatible).
$vcvarsVerArg = ""
$msvcRoot = Join-Path $vsPath "VC\Tools\MSVC"
if (Test-Path $msvcRoot) {
  $installed = @(Get-ChildItem -Path $msvcRoot -Directory |
    Where-Object { Test-Path (Join-Path $_.FullName "bin\Hostx64\x64\cl.exe") } |
    Sort-Object { try { [version]$_.Name } catch { [version]"0.0.0" } } -Descending)
  $preferred = $installed | Where-Object { $_.Name -notmatch '^14\.52\.' } | Select-Object -First 1
  if ($preferred) {
    $vcvarsVerArg = "-vcvars_ver=$($preferred.Name)"
    Write-Host "Selected MSVC toolset: $($preferred.Name)"
  } elseif ($installed.Count -gt 0) {
    Write-Host "Using default MSVC toolset: $($installed[0].Name)"
  }
}

$verDefine = ""
if ($env:APP_VERSION -and ($env:APP_VERSION -match '^[0-9]+\.[0-9]+\.[0-9]+$')) {
  $verDefine = "/DCATCURSOR_VERSION_STR=\`"$($env:APP_VERSION)\`""
}

# Keep ALL temporary files inside project build\ directory (zero C: / %TEMP% writes)
$bat = Join-Path $buildDir "compile.bat"
@"
@echo off
set TEMP=$tmpDir
set TMP=$tmpDir
call "$vcvars" $vcvarsVerArg >nul
if errorlevel 1 exit /b 1
rc.exe /nologo /fo "$buildDir\resource.res" "$projDir\src\resource.rc"
if errorlevel 1 exit /b 1
cl.exe /nologo /std:c++20 /EHsc /O2 /Oi /Ot /GL /fp:fast /arch:SSE2 /MT /utf-8 /W4 /DUNICODE /D_UNICODE /DNDEBUG $verDefine ^
  /Fo"$buildDir\main.obj" /Fe"$projDir\CatCursor.exe" ^
  "$projDir\src\main.cpp" "$buildDir\resource.res" ^
  /link /SUBSYSTEM:WINDOWS /LTCG /OPT:REF /OPT:ICF /MANIFEST:NO /MAP:"$buildDir\CatCursor.map"
"@ | Set-Content -Path $bat -Encoding ASCII

cmd /c "`"$bat`""
if ($LASTEXITCODE -ne 0) { throw "Build failed with exit code $LASTEXITCODE" }

$exe = Join-Path $projDir "CatCursor.exe"
$info = Get-Item $exe
Write-Host ("Built successfully: {0} ({1:N1} KB)" -f $info.FullName, ($info.Length / 1024.0))
