@echo off
call "%~dp0build_dev.bat" || exit /b 1
powershell.exe -NoProfile -File "%~dp0scripts\hortator_package.ps1" -Kind Patch
exit /b %ERRORLEVEL%
