"""Действия, которые может выполнять Джарвис."""
import base64
import os
import re
import shutil
import subprocess
import webbrowser
from pathlib import Path

MAX_OUTPUT = 8000
# Без подтверждения идут только одиночные команды чтения из этого списка.
SAFE_PS = re.compile(
    r"(Get-(Process|Service|Date|ChildItem|Volume|PSDrive|ComputerInfo|NetIPAddress|HotFix))"
    r"( +-?[A-Za-z0-9_:\\.*]+)*", re.IGNORECASE)


def _path(p: str) -> Path:
    return Path(os.path.expandvars(os.path.expanduser(p))).resolve()


def powershell(command: str, timeout: int = 120) -> str:
    script = ("$ProgressPreference='SilentlyContinue';"
              "[Console]::OutputEncoding=[Text.Encoding]::UTF8;" + command)
    encoded = base64.b64encode(script.encode("utf-16-le")).decode()
    r = subprocess.run(
        ["powershell", "-NoProfile", "-NonInteractive", "-EncodedCommand", encoded],
        capture_output=True, timeout=timeout,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    out = (r.stdout + r.stderr).decode("utf-8", "replace").strip()
    return f"код выхода {r.returncode}\n{out}"[:MAX_OUTPUT]


def open_app(name: str) -> str:
    """Ищет приложение в меню «Пуск» (включая приложения из Store) и запускает."""
    listing = powershell("Get-StartApps | ForEach-Object { $_.Name + '|' + $_.AppID }")
    apps = [line.rsplit("|", 1) for line in listing.splitlines()[1:] if "|" in line]
    query = name.lower().strip()
    matches = [a for a in apps if a[0].lower() == query] or \
              [a for a in apps if query and query in a[0].lower()]
    if not matches:
        names = ", ".join(a[0] for a in apps)
        return f"Приложение не найдено. Повтори с точным именем из списка: {names}"[:MAX_OUTPUT]
    title, app_id = min(matches, key=lambda a: len(a[0]))
    # Через проводник программа стартует с обычными правами, а не админскими.
    subprocess.Popen(["explorer.exe", f"shell:AppsFolder\\{app_id}"])
    return f"Запущено: {title}"


def open_path(path: str) -> str:
    subprocess.Popen(["explorer.exe", str(_path(path))])
    return "Открыто"


def open_url(url: str) -> str:
    if not url.lower().startswith(("http://", "https://")):
        return "Разрешены только ссылки http и https"
    webbrowser.open(url)
    return "Открыто в браузере"


def list_dir(path: str) -> str:
    items = sorted(_path(path).iterdir(), key=lambda p: (p.is_file(), p.name.lower()))
    return "\n".join(p.name + ("\\" if p.is_dir() else "") for p in items)[:MAX_OUTPUT] or "Пусто"


def find_files(folder: str, pattern: str) -> str:
    found = []
    for root, _, files in os.walk(_path(folder)):
        for f in files:
            if Path(f.lower()).match(pattern.lower()):
                found.append(os.path.join(root, f))
                if len(found) >= 50:
                    return "\n".join(found)
    return "\n".join(found) or "Ничего не найдено"


def read_file(path: str) -> str:
    with open(_path(path), encoding="utf-8", errors="replace") as f:
        return f.read(MAX_OUTPUT)


def write_file(path: str, content: str, append: bool = False) -> str:
    target = _path(path)
    target.parent.mkdir(parents=True, exist_ok=True)
    with open(target, "a" if append else "w", encoding="utf-8") as f:
        f.write(content)
    return f"Записано: {target}"


def move_path(source: str, destination: str) -> str:
    src, dst = _path(source), _path(destination)
    if dst.is_dir():
        dst = dst / src.name
    if dst.exists():
        return f"Уже существует: {dst}. Ничего не перемещено."
    shutil.move(str(src), str(dst))
    return f"Перемещено в {dst}"


def delete_path(path: str) -> str:
    from send2trash import send2trash
    target = _path(path)
    send2trash(str(target))
    return f"Отправлено в корзину: {target}"


def _schema(tool_name, description, **props):
    optional = {"append"}
    return {"type": "function", "function": {
        "name": tool_name, "description": description,
        "parameters": {"type": "object", "properties": props,
                       "required": [p for p in props if p not in optional]}}}


S = {"type": "string"}
SCHEMAS = [
    _schema("open_app", "Запустить установленное приложение по названию", name=S),
    _schema("open_path", "Открыть файл или папку", path=S),
    _schema("open_url", "Открыть сайт или поиск в браузере", url=S),
    _schema("list_dir", "Показать содержимое папки", path=S),
    _schema("find_files", "Найти файлы по маске, например *.pdf", folder=S, pattern=S),
    _schema("read_file", "Прочитать текстовый файл", path=S),
    _schema("write_file", "Создать или изменить текстовый файл", path=S, content=S,
            append={"type": "boolean"}),
    _schema("move_path", "Переместить или переименовать", source=S, destination=S),
    _schema("delete_path", "Удалить в корзину", path=S),
    _schema("powershell", "Выполнить команду PowerShell (с правами администратора): "
            "настройки системы, процессы, службы, установка программ и всё остальное", command=S),
]
FUNCTIONS = {s["function"]["name"]: globals()[s["function"]["name"]] for s in SCHEMAS}


# Эти типы открываются без подтверждения, всё остальное спрашивает.
SAFE_OPEN = {".txt", ".md", ".pdf", ".png", ".jpg", ".jpeg", ".gif", ".bmp", ".webp",
             ".mp3", ".wav", ".flac", ".mp4", ".mkv", ".avi", ".docx", ".xlsx", ".pptx", ".csv"}


def needs_confirm(name: str, args: dict, saw_data: bool) -> bool:
    """saw_data: в этом запросе модель уже читала файлы или вывод команд."""
    if name in ("write_file", "move_path", "delete_path"):
        return True
    # Сетевые пути могут отдать наружу данные учётной записи.
    if any(str(v).replace("/", "\\").startswith("\\\\") or
           (name == "powershell" and "\\\\" in str(v)) for v in args.values()):
        return True
    if name == "powershell":
        return saw_data or not SAFE_PS.fullmatch(args.get("command", "").strip())
    if name == "open_path":
        p = _path(args.get("path", ""))
        return not (p.is_dir() or p.suffix.lower() in SAFE_OPEN)
    if name == "open_url":
        # Чтобы текст из файла не смог незаметно отправить данные по ссылке.
        return saw_data
    return False
