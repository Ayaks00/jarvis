# Джарвис

Голосовой ассистент для Windows: `Ctrl+J`, сфера по центру экрана, голосовая команда.

## Установка

1. `git clone https://github.com/Ayaks00/jarvis` (если уже есть: `git pull`).
2. Дважды щёлкните `install.bat` и разрешите права администратора.
3. Когда спросит, вставьте API-ключ с platform.deepseek.com (платный).
4. Дождитесь сферы с надписью «Джарвис готов». Первый запуск качает модель распознавания.

Дальше запускается сам при входе в Windows. После `git pull` запустите `install.bat` ещё раз.

**Не вписывайте ключ в `config.ini` внутри репозитория**, чтобы он не попал на GitHub.
Настройки установленной версии лежат в `C:\Program Files\Jarvis\config.ini`.

## Управление

`Ctrl+J` начинает запись. Повторное нажатие заканчивает запись или отменяет выполнение.

## Важно

- Пока Джарвис запущен, `Ctrl+J` не работает в других программах.
- Изменение файлов и большинство команд PowerShell требуют подтверждения.
- Текст команд, содержимое читаемых файлов и вывод команд отправляются в DeepSeek.
- Лог: `C:\Program Files\Jarvis\jarvis.log`

## Удаление (PowerShell от администратора)

```powershell
Stop-ScheduledTask Jarvis; Unregister-ScheduledTask Jarvis -Confirm:$false
Remove-Item "$env:ProgramFiles\Jarvis" -Recurse
```
