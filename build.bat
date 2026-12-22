@echo off
rem Double-click to build Turbo Dash and install it into Geode's mods folder.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0build.ps1" %*
pause
