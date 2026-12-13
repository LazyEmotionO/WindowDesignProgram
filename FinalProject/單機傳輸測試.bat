@echo off
rem EdgeFlow single-PC transfer test launcher.
rem Kept ASCII-only on purpose: cmd.exe mis-reads batch files that contain UTF-8 text.
set "PS1=%~dp0scripts\single-pc-test.ps1"
if not exist "%PS1%" set "PS1=%~dp0tools\single-pc-test.ps1"
if not exist "%PS1%" (
  echo single-pc-test.ps1 not found. Please copy the whole folder, not only this file.
  pause
  exit /b 1
)
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%PS1%"
