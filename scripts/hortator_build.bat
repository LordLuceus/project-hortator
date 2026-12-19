@echo off
setlocal DisableDelayedExpansion
set "ROOT=%~dp0.."
set "BUILD=%ROOT%\MSVC2022_64"
if not exist "%BUILD%\CMakeCache.txt" (
    echo Configure MSVC2022_64 first with run_prebuild.sh in Git Bash. 1>&2
    exit /b 1
)

if not defined HORTATOR_VCVARS64 (
    set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
)
if not defined HORTATOR_VCVARS64 if exist "%VSWHERE%" (
    for /f "usebackq delims=" %%I in (`call "%VSWHERE%" -latest -products * -version "[17.0,18.0)" -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "HORTATOR_VCVARS64=%%I\VC\Auxiliary\Build\vcvars64.bat"
)
if not exist "%HORTATOR_VCVARS64%" (
    echo Set HORTATOR_VCVARS64 to the full path of vcvars64.bat for VS 2022. 1>&2
    exit /b 1
)
call "%HORTATOR_VCVARS64%" || exit /b 1
pushd "%BUILD%" || exit /b 1
cmake %*
set "RESULT=%ERRORLEVEL%"
popd
exit /b %RESULT%
