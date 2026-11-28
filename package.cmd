@echo off
setlocal enabledelayedexpansion

cd /d "%~dp0"

if not exist dist\RadianceHDR.exe (
    echo [ERROR] dist\RadianceHDR.exe not found. Run build.cmd first.
    exit /b 1
)

where cl >nul 2>&1
if errorlevel 1 (
    set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
    for /f "usebackq delims=" %%i in (`"!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
    if not defined VS (
        echo [ERROR] Visual Studio C++ Build Tools not found.
        exit /b 1
    )
    call "!VS!\VC\Auxiliary\Build\vcvars64.bat" >nul
)

echo === [1/3] Creating Portable Package (release\RadianceHDR-Portable-win-x64.zip) ===
if exist release rmdir /s /q release
mkdir release
if exist build\portable_stage rmdir /s /q build\portable_stage
mkdir build\portable_stage
xcopy /E /I /Q /Y dist\* build\portable_stage\ >nul || exit /b 1
if exist build\portable_stage\RadianceHDR.ini del /q build\portable_stage\RadianceHDR.ini
if exist build\portable_stage\RadianceHDR.crash.log del /q build\portable_stage\RadianceHDR.crash.log
copy /Y README.md build\portable_stage\ >nul || exit /b 1
if exist LICENSE copy /Y LICENSE build\portable_stage\ >nul

powershell -NoProfile -Command "$ProgressPreference='SilentlyContinue'; Add-Type -AssemblyName System.IO.Compression.FileSystem; [System.IO.Compression.ZipFile]::CreateFromDirectory('build\portable_stage', 'release\RadianceHDR-Portable-win-x64.zip', [System.IO.Compression.CompressionLevel]::Optimal, $false)" || exit /b 1

echo === [2/3] Building Native Setup Installer (release\RadianceHDR-Setup-win-x64.exe) ===
rc.exe /nologo /fo build\setup.res installer\setup.rc || exit /b 1
cl.exe /nologo /O2 /MT /EHsc /std:c++17 /W3 /DUNICODE /D_UNICODE installer\RadianceSetup.cpp build\setup.res /Fe:release\RadianceHDR-Setup-win-x64.exe /link /SUBSYSTEM:WINDOWS shell32.lib ole32.lib advapi32.lib user32.lib || exit /b 1
del /q RadianceSetup.obj 2>nul

echo === [3/3] Verifying Installer Payload ===
release\RadianceHDR-Setup-win-x64.exe --verify-payload || exit /b 1

echo.
echo [SUCCESS] Created portable ZIP and installable EXE in release\:
dir /b release
exit /b 0
