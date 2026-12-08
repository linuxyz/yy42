@echo off
"%~dp0..\build\g0\y1-g0.exe" --no-warnings "%~dp0compiler_main.y1" %*
exit /b %errorlevel%
