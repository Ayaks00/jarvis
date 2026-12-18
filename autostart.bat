@echo off
rem Запуск Джарвиса при входе в Windows: с правами администратора и без окна UAC.
net session >nul 2>&1
if errorlevel 1 (
  powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
  exit /b
)
cd /d "%~dp0"
if not exist build\bin\jarvis.exe (
  echo Сначала соберите проект: build.bat
  pause
  exit /b 1
)
powershell -NoProfile -Command "$a=New-ScheduledTaskAction -Execute '%~dp0build\bin\jarvis.exe' -WorkingDirectory '%~dp0'; $t=New-ScheduledTaskTrigger -AtLogOn -User $env:USERNAME; $p=New-ScheduledTaskPrincipal -UserId $env:USERNAME -RunLevel Highest -LogonType Interactive; $s=New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit ([TimeSpan]::Zero); Register-ScheduledTask -TaskName Jarvis -Action $a -Trigger $t -Principal $p -Settings $s -Force | Out-Null"
echo Готово: Джарвис будет запускаться при входе в Windows.
pause
