# Запускать из PowerShell от имени администратора.
#Requires -RunAsAdministrator
$ErrorActionPreference = "Stop"
# Папка в Program Files: обычные программы не смогут подменить код, который идёт с правами админа.
$dir = "$env:ProgramFiles\Jarvis"
Stop-ScheduledTask -TaskName Jarvis -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $dir | Out-Null
Copy-Item "$PSScriptRoot\*.py", "$PSScriptRoot\requirements.txt" $dir -Force
if (-not (Test-Path "$dir\config.ini")) { Copy-Item "$PSScriptRoot\config.ini" $dir }

# Если Python 3.12 нет, ставим его сами.
$python = $null
try { $python = & py -3.12 -c "import sys; print(sys.executable)" 2>$null } catch {}
if (-not $python) {
    winget install -e --id Python.Python.3.12 --scope machine --accept-package-agreements --accept-source-agreements
    $python = "$env:ProgramFiles\Python312\python.exe"
    if (-not (Test-Path $python)) { throw "Не удалось поставить Python 3.12. Установите его с python.org и запустите снова." }
}
& $python -m venv "$dir\venv"
if ($LASTEXITCODE) { throw "Не удалось создать окружение Python" }
& "$dir\venv\Scripts\python.exe" -m pip install -r "$dir\requirements.txt"
if ($LASTEXITCODE) { throw "Не удалось установить библиотеки" }

$key = Read-Host "API-ключ DeepSeek (Enter, чтобы не менять)"
if ($key) {
    (Get-Content "$dir\config.ini" -Encoding UTF8) -replace '^api_key.*', "api_key = $key" |
        Set-Content "$dir\config.ini" -Encoding UTF8
}

$user = "$env:USERDOMAIN\$env:USERNAME"
$action = New-ScheduledTaskAction -Execute "$dir\venv\Scripts\pythonw.exe" -Argument "`"$dir\main.py`"" -WorkingDirectory $dir
$trigger = New-ScheduledTaskTrigger -AtLogOn -User $user
$principal = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Highest
$settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit 0
Register-ScheduledTask -TaskName Jarvis -Action $action -Trigger $trigger -Principal $principal -Settings $settings -Force | Out-Null
Start-ScheduledTask -TaskName Jarvis
Write-Host "Готово. Первый запуск качает модель распознавания (около 1,6 ГБ)."
