@echo off
call "%~dp0scripts\hortator_build.bat" -S "%~dp0." -B . -DOPENMW_LTO_BUILD=OFF
exit /b %ERRORLEVEL%
