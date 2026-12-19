@echo off
call "%~dp0scripts\hortator_build.bat" --build . --config Release --target openmw -- /m /verbosity:minimal
exit /b %ERRORLEVEL%
