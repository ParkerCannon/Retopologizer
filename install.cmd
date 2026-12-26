@echo off
rem Installs build prerequisites, the local toolchain, Qt, engines and the app.
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\setup.ps1" %*
if errorlevel 1 pause
endlocal
