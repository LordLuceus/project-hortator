@echo off
call "%~dp0scripts\hortator_build.bat" --build . --config RelWithDebInfo --target openmw openmw-launcher openmw-wizard openmw-iniimporter openmw-navmeshtool openmw-cs esmtool -- /m /verbosity:minimal
exit /b %ERRORLEVEL%
