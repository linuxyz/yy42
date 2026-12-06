@echo off
rem Bootstrap launcher: interpreter implementation is g1/main.y1, hosted by g0.
"%~dp0..\build\g0\y1-g0.exe" "%~dp0main.y1" %*
exit /b %errorlevel%
