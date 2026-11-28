@echo off
setlocal enabledelayedexpansion

cd /d "%~dp0"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo [ERROR] vswhere.exe not found. Install Visual Studio 2022 Build Tools with C++ workload.
    exit /b 1
)

for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS (
    echo [ERROR] Visual Studio C++ Build Tools not found.
    exit /b 1
)

call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
    echo [ERROR] Failed to initialize vcvars64.bat.
    exit /b 1
)

where cmake >nul 2>&1
if errorlevel 1 (
    set "PATH=%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"
)

echo === [1/5] Validating HLSL Shader with FXC ===
set "FXC="
for /f "delims=" %%f in ('dir /b /s "%WindowsSdkDir%bin\%WindowsSDKVersion%x64\fxc.exe" 2^>nul') do set "FXC=%%f"
if not defined FXC (
    for /f "delims=" %%f in ('dir /b /s "C:\Program Files (x86)\Windows Kits\10\bin\10.*\x64\fxc.exe" 2^>nul') do set "FXC=%%f"
)
if defined FXC (
    "%FXC%" /nologo /T vs_5_0 /E VSMain /Fo NUL shaders\InverseToneMap.hlsl || exit /b 1
    "%FXC%" /nologo /T ps_5_0 /E PSMain /Fo NUL shaders\InverseToneMap.hlsl || exit /b 1
    echo FXC shader validation passed.
) else (
    echo [WARN] fxc.exe not found on PATH; runtime D3DCompile check will run in tests.
)

echo === [2/5] Configuring and Building Native Core (CMake Release) ===
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 || exit /b 1
cmake --build build --config Release || exit /b 1

echo === [3/5] Running Native Core Tests ===
build\Release\RadianceHDRTests.exe || exit /b 1

echo === [4/5] Publishing Standalone Radiance HDR EXE ===
if exist dist rmdir /s /q dist
if not exist build\.appdata\NuGet mkdir build\.appdata\NuGet
if not exist build\.nuget_pkgs mkdir build\.nuget_pkgs
set "APPDATA=%~dp0build\.appdata"
set "NUGET_PACKAGES=%~dp0build\.nuget_pkgs"
dotnet restore ui\RadianceHDR.UI\RadianceHDR.UI.csproj -r win-x64 --configfile ui\RadianceHDR.UI\NuGet.Config --nologo || exit /b 1
dotnet publish ui\RadianceHDR.UI\RadianceHDR.UI.csproj -c Release -r win-x64 --self-contained true --no-restore -o dist --nologo || exit /b 1

echo === [5/5] Assembling Runnable Bundle in dist\ ===
if not exist dist\shaders mkdir dist\shaders
if not exist dist\presets mkdir dist\presets
copy /Y shaders\InverseToneMap.hlsl dist\shaders\ >nul || exit /b 1
copy /Y presets\*.ini dist\presets\ >nul || exit /b 1

call package.cmd || exit /b 1

echo.
echo [SUCCESS] Build, tests, and portable/installer packaging complete!
exit /b 0
