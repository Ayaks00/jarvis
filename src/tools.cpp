// Действия, которые может выполнять Джарвис.
#include "tools.h"
#include "common.h"
#include <shellapi.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <vector>

namespace fs = std::filesystem;

namespace {
std::wstring lower(std::wstring s) {
    if (!s.empty()) CharLowerBuffW(&s[0], (DWORD)s.size());
    return s;
}

fs::path toPath(const std::string& text) {
    std::wstring s = wide(text);
    if (!s.empty() && s[0] == L'~') s = L"%USERPROFILE%" + s.substr(1);
    wchar_t expanded[32768];
    DWORD n = ExpandEnvironmentStringsW(s.c_str(), expanded, 32768);
    if (n > 0 && n <= 32768) s = expanded;
    return fs::absolute(fs::path(s)).lexically_normal();
}

std::string show(const fs::path& p) { return utf8(p.wstring()); }

std::string base64(const unsigned char* data, size_t n) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < n; i += 3) {
        unsigned v = data[i] << 16 | (i + 1 < n ? data[i + 1] << 8 : 0) | (i + 2 < n ? data[i + 2] : 0);
        out += t[v >> 18];
        out += t[(v >> 12) & 63];
        out += i + 1 < n ? t[(v >> 6) & 63] : '=';
        out += i + 2 < n ? t[v & 63] : '=';
    }
    return out;
}

std::string powershell(const std::string& command) {
    std::wstring script = L"$ProgressPreference='SilentlyContinue';"
                          L"[Console]::OutputEncoding=[Text.Encoding]::UTF8;" + wide(command);
    std::wstring cmd = L"powershell.exe -NoProfile -NonInteractive -EncodedCommand " +
        wide(base64(reinterpret_cast<const unsigned char*>(script.data()), script.size() * 2));

    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    if (!CreatePipe(&read, &write, &sa, 0)) return "Ошибка: не удалось создать канал";
    SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = write;
    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(write);
    if (!ok) {
        CloseHandle(read);
        return "Ошибка: PowerShell не запустился";
    }
    // Читаем вывод, пока процесс работает, и ограничиваем время.
    std::string out;
    ULONGLONG start = GetTickCount64();
    bool timedOut = false;
    for (;;) {
        bool finished = WaitForSingleObject(pi.hProcess, 20) == WAIT_OBJECT_0;
        DWORD available = 0;
        while (PeekNamedPipe(read, nullptr, 0, nullptr, &available, nullptr) && available) {
            char buf[4096];
            DWORD got = 0;
            if (!ReadFile(read, buf, sizeof(buf), &got, nullptr) || !got) break;
            if (out.size() < 16000) out.append(buf, got);
            if (GetTickCount64() - start > 120000) break;
        }
        if (finished) break;
        if (GetTickCount64() - start > 120000) {
            TerminateProcess(pi.hProcess, 1);
            timedOut = true;
            break;
        }
    }
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(read);
    if (timedOut) return "Команда прервана по таймауту\n" + clip(out);
    return "код выхода " + std::to_string(code) + "\n" + clip(out);
}

// Через проводник программа стартует с обычными правами, даже если Джарвис запущен от админа.
std::string viaExplorer(const std::wstring& target) {
    std::wstring args = L"\"" + target + L"\"";
    auto code = (INT_PTR)ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
    return code > 32 ? "Открыто" : "Не удалось открыть";
}

std::string openApp(const std::string& name) {
    std::istringstream lines(powershell("Get-StartApps | ForEach-Object { $_.Name + '|' + $_.AppID }"));
    std::wstring query = lower(wide(name)), bestName, bestId;
    std::string line, all;
    bool exact = false;
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t bar = line.rfind('|');
        if (bar == std::string::npos) continue;
        std::wstring title = wide(line.substr(0, bar)), low = lower(title);
        all += line.substr(0, bar) + ", ";
        bool same = low == query;
        if (query.empty() || low.find(query) == std::wstring::npos || (exact && !same)) continue;
        if (bestId.empty() || (same && !exact) || title.size() < bestName.size()) {
            bestName = title;
            bestId = wide(line.substr(bar + 1));
            exact = same;
        }
    }
    if (bestId.empty()) return clip("Приложение не найдено. Повтори с точным именем из списка: " + all);
    viaExplorer(L"shell:AppsFolder\\" + bestId);
    return "Запущено: " + utf8(bestName);
}

bool wildcard(const wchar_t* pattern, const wchar_t* text) {
    if (!*pattern) return !*text;
    if (*pattern == L'*') return wildcard(pattern + 1, text) || (*text && wildcard(pattern, text + 1));
    return *text && (*pattern == L'?' || *pattern == *text) && wildcard(pattern + 1, text + 1);
}

std::string listDir(const fs::path& dir) {
    std::string out;
    for (const auto& e : fs::directory_iterator(dir)) {
        out += utf8(e.path().filename().wstring()) + (e.is_directory() ? "\\\n" : "\n");
        if (out.size() > 8000) break;
    }
    return out.empty() ? "Пусто" : clip(out);
}

std::string findFiles(const fs::path& folder, const std::string& pattern) {
    std::wstring mask = lower(wide(pattern));
    std::string out;
    int count = 0;
    std::error_code ec;
    fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end;
    for (; !ec && it != end && count < 50; it.increment(ec)) {
        if (wildcard(mask.c_str(), lower(it->path().filename().wstring()).c_str())) {
            out += show(it->path()) + "\n";
            ++count;
        }
    }
    return out.empty() ? "Ничего не найдено" : clip(out);
}

std::string readFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return "Ошибка: файл не открывается";
    std::string data(8000, '\0');
    f.read(&data[0], data.size());
    data.resize((size_t)f.gcount());
    return data;
}

std::string writeFile(const fs::path& p, const std::string& content, bool append) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | (append ? std::ios::app : std::ios::trunc));
    if (!f || !(f << content)) return "Ошибка: не удалось записать";
    return "Записано: " + show(p);
}

std::string movePath(const fs::path& from, fs::path to) {
    if (fs::is_directory(to)) to /= from.filename();
    if (fs::exists(to)) return "Уже существует: " + show(to) + ". Ничего не перемещено.";
    if (!MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_COPY_ALLOWED))
        return "Ошибка перемещения " + std::to_string(GetLastError());
    return "Перемещено в " + show(to);
}

std::string deletePath(const fs::path& p) {
    if (p.wstring().find_first_of(L"*?") != std::wstring::npos) return "Маски при удалении запрещены";
    std::wstring from = p.wstring();
    from.push_back(L'\0');  // список путей заканчивается двумя нулями
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    // Если корзина недоступна, Windows предупредит перед удалением навсегда.
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING;
    if (SHFileOperationW(&op) != 0 || op.fAnyOperationsAborted) return "Ошибка: не удалено";
    return "Отправлено в корзину: " + show(p);
}
}  // namespace

json toolSchemas() {
    auto schema = [](const char* name, const char* description, std::vector<const char*> args) {
        json props = json::object(), required = json::array();
        for (const char* a : args) {
            bool optional = std::string(a) == "append";
            props[a] = {{"type", optional ? "boolean" : "string"}};
            if (!optional) required.push_back(a);
        }
        return json{{"type", "function"},
                    {"function", {{"name", name}, {"description", description},
                                  {"parameters", {{"type", "object"}, {"properties", props},
                                                  {"required", required}}}}}};
    };
    return json::array({
        schema("open_app", "Запустить установленное приложение по названию", {"name"}),
        schema("open_path", "Открыть файл или папку", {"path"}),
        schema("open_url", "Открыть сайт или поиск в браузере", {"url"}),
        schema("list_dir", "Показать содержимое папки", {"path"}),
        schema("find_files", "Найти файлы по маске, например *.pdf", {"folder", "pattern"}),
        schema("read_file", "Прочитать текстовый файл", {"path"}),
        schema("write_file", "Создать или изменить текстовый файл", {"path", "content", "append"}),
        schema("move_path", "Переместить или переименовать", {"source", "destination"}),
        schema("delete_path", "Удалить в корзину", {"path"}),
        schema("powershell", "Выполнить команду PowerShell: настройки системы, процессы, "
                             "службы, установка программ и всё остальное", {"command"}),
    });
}

bool needsConfirm(const std::string& name, const json& args, bool sawData) {
    if (name == "write_file" || name == "move_path" || name == "delete_path") return true;
    // Сетевые пути могут отдать наружу данные учётной записи.
    for (const auto& item : args.items()) {
        if (!item.value().is_string()) continue;
        std::string v = item.value().get<std::string>();
        std::replace(v.begin(), v.end(), '/', '\\');
        if (v.rfind("\\\\", 0) == 0) return true;
        if (name == "powershell" && v.find("\\\\") != std::string::npos) return true;
    }
    if (name == "powershell") {
        // Без подтверждения идут только одиночные команды чтения из этого списка.
        static const std::regex safe(
            "(Get-(Process|Service|Date|ChildItem|Volume|PSDrive|ComputerInfo|NetIPAddress|HotFix))"
            "( +-?[A-Za-z0-9_:\\\\.*]+)*", std::regex::icase);
        std::string c = args.value("command", "");
        return sawData || c.size() > 200 || !std::regex_match(c, safe);
    }
    if (name == "open_path") {
        static const std::set<std::wstring> safeTypes = {
            L".txt", L".md", L".pdf", L".png", L".jpg", L".jpeg", L".gif", L".bmp", L".webp",
            L".mp3", L".wav", L".flac", L".mp4", L".mkv", L".avi", L".docx", L".xlsx", L".pptx", L".csv"};
        fs::path p = toPath(args.value("path", ""));
        std::error_code ec;
        return !(fs::is_directory(p, ec) || safeTypes.count(lower(p.extension().wstring())));
    }
    // Чтобы текст из файла не смог незаметно отправить данные по ссылке.
    if (name == "open_url") return sawData;
    return false;
}

std::string runTool(const std::string& name, const json& a) {
    auto s = [&](const char* key) { return a.at(key).get<std::string>(); };
    if (name == "open_app") return openApp(s("name"));
    if (name == "open_path") return viaExplorer(toPath(s("path")).wstring());
    if (name == "open_url") {
        std::wstring url = wide(s("url")), low = lower(url);
        if (low.rfind(L"http://", 0) != 0 && low.rfind(L"https://", 0) != 0)
            return "Разрешены только ссылки http и https";
        ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return "Открыто в браузере";
    }
    if (name == "list_dir") return listDir(toPath(s("path")));
    if (name == "find_files") return findFiles(toPath(s("folder")), s("pattern"));
    if (name == "read_file") return readFile(toPath(s("path")));
    if (name == "write_file") return writeFile(toPath(s("path")), s("content"), a.value("append", false));
    if (name == "move_path") return movePath(toPath(s("source")), toPath(s("destination")));
    if (name == "delete_path") return deletePath(toPath(s("path")));
    if (name == "powershell") return powershell(s("command"));
    return "Неизвестное действие";
}
