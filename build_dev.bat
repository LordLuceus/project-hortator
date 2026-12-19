@echo off
call "%~dp0scripts\hortator_build.bat" --build . --config RelWithDebInfo --target openmw -- /m /verbosity:minimal
exit /b %ERRORLEVEL%
