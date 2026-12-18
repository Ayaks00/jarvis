@echo off
rem Собирает и запускает Джарвиса от имени администратора (одно окно UAC).
cd /d "%~dp0"
call build.bat
if errorlevel 1 exit /b 1
powershell -NoProfile -Command "Start-Process -FilePath '%~dp0build\bin\jarvis.exe' -WorkingDirectory '%~dp0' -Verb RunAs"
