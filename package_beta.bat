@echo off
call "%~dp0build_beta.bat" || exit /b 1
powershell.exe -NoProfile -File "%~dp0scripts\hortator_package.ps1" -Kind Beta
exit /b %ERRORLEVEL%
