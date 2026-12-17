@echo off
rem Двойной клик: скачать обновления с GitHub и переустановить.
cd /d "%~dp0"
git pull
if errorlevel 1 (
    pause
    exit /b 1
)
call "%~dp0install.bat"
