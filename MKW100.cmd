@echo off
title MKW100
echo Starting MKW100...
set "MKW100_HERE=%~dp0"
set "MKW100_REPORT="
if "%~1"=="--report" set "MKW100_REPORT=1"
powershell.exe -NoProfile -ExecutionPolicy Bypass -Command "$ErrorActionPreference = 'Stop'; Set-Location -LiteralPath $env:MKW100_HERE; & .\scripts\mkw100\build-window.ps1 -Start -Report:($env:MKW100_REPORT -eq '1'); exit $LASTEXITCODE"
if not errorlevel 1 exit /b 0
echo.
echo The MKW100 window could not be started. You can install and play without it: start Install-MKW100.cmd.
pause
exit /b 1
