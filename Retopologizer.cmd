@echo off
rem One-click launcher. Builds/installs first if Retopologizer is not present.
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\launch.ps1" %*
if errorlevel 1 pause
endlocal
