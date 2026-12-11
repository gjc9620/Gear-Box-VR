@echo off
setlocal
if "%~1"=="" goto picker
powershell.exe -NoProfile -STA -ExecutionPolicy Bypass -File "%~dp0Install.ps1" -SourceRoot "%~f1"
goto finish
:picker
powershell.exe -NoProfile -STA -ExecutionPolicy Bypass -File "%~dp0Install.ps1"
:finish
set "installerExit=%errorlevel%"
echo.
pause
exit /b %installerExit%
