REM SPDX-License-Identifier: GPL-3.0-only
@echo off
rem Pokemon Stadium Trilogy - Windows Setup.
rem Double-click this file, or drag your ROM folder (or a ROM file) onto it.
rem Everything is done by setup\Setup.ps1 (PowerShell, built into Windows 10/11).
cd /d "%~dp0"
if "%~1"=="" (
    powershell -NoProfile -ExecutionPolicy Bypass -File "setup\Setup.ps1"
) else (
    powershell -NoProfile -ExecutionPolicy Bypass -File "setup\Setup.ps1" -Roms "%~1"
)
echo.
pause
