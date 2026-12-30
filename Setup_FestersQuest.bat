@echo off
title Fester's Quest HD-2D — Setup Wizard
powershell.exe -NoProfile -ExecutionPolicy Bypass -STA -File "%~dp0tools\SetupWizard.ps1"
if errorlevel 1 (
    echo.
    echo Setup Wizard failed to launch. Try running directly in PowerShell:
    echo   powershell -ExecutionPolicy Bypass -File tools\build_and_package.ps1
    pause
)
