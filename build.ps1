# Compila ProPad.exe (y las pruebas) con el compilador de Microsoft.
$ErrorActionPreference = 'Stop'
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'No se encontro el compilador C++ de Microsoft.' }

$out = Join-Path $PSScriptRoot 'build'
New-Item -ItemType Directory -Force $out | Out-Null

$flags = '/nologo /std:c++17 /utf-8 /EHsc /W4 /O1 /MT /DUNICODE /D_UNICODE'
$libs = 'user32.lib gdi32.lib shell32.lib advapi32.lib setupapi.lib cfgmgr32.lib hid.lib'
# Un .bat evita los problemas de comillas entre PowerShell y cmd.
$bat = Join-Path $out 'compile.bat'
@"
@echo off
chcp 65001 >nul
set "PATH=%PATH%;%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
call "$vs\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
cl $flags ..\src\main.cpp /Fe:ProPad.exe /link /SUBSYSTEM:WINDOWS $libs || exit /b 1
cl $flags ..\tests\test.cpp /Fe:test.exe /link $libs xinput.lib || exit /b 1
"@ | ForEach-Object { [IO.File]::WriteAllText($bat, $_) }
& $bat
if ($LASTEXITCODE -ne 0) { throw "La compilacion fallo ($LASTEXITCODE)." }
Write-Host "Listo: $out\ProPad.exe"
