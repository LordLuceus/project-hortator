@echo off
call "%~dp0scripts\hortator_build.bat" --build . --config RelWithDebInfo --target esmtool -- /m /verbosity:minimal
exit /b %ERRORLEVEL%
