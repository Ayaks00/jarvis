// Джарвис: Ctrl+J, голосовая команда, выполнение.
#include "agent.h"
#include "common.h"
#include "overlay.h"
#include <mmsystem.h>
#include <urlmon.h>
#include <objbase.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <thread>
#include <vector>
#include <whisper.h>

namespace fs = std::filesystem;

namespace {
constexpr int RATE = 16000, BLOCK = 1600;  // блок 0,1 с
std::atomic<bool> busy{true}, ready{false}, recording{false}, stopRecording{false}, cancel{false};
std::unique_ptr<Agent> agent;
whisper_context* whisper = nullptr;

void logLine(const std::string& s) {
    OutputDebugStringW((wide(s) + L"\n").c_str());  // видно в консоли отладки VS Code
    std::ofstream("jarvis.log", std::ios::app) << s << "\n";
}

// Пишет с микрофона до паузы после речи. Пустой результат: ничего не сказали.
std::vector<float> record() {
    WAVEFORMATEX format{WAVE_FORMAT_PCM, 1, RATE, RATE * 2, 2, 16, 0};
    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HWAVEIN mic = nullptr;
    if (waveInOpen(&mic, WAVE_MAPPER, &format, (DWORD_PTR)event, 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
        CloseHandle(event);
        throw std::runtime_error("микрофон недоступен");
    }
    constexpr int BUFFERS = 4;
    std::vector<short> data[BUFFERS];
    WAVEHDR headers[BUFFERS]{};
    for (int i = 0; i < BUFFERS; ++i) {
        data[i].resize(BLOCK);
        headers[i].lpData = (LPSTR)data[i].data();
        headers[i].dwBufferLength = BLOCK * 2;
        waveInPrepareHeader(mic, &headers[i], sizeof(WAVEHDR));
        waveInAddBuffer(mic, &headers[i], sizeof(WAVEHDR));
    }
    waveInStart(mic);

    std::vector<float> audio;
    float noise = 1.0f, quiet = 0;
    bool speaking = false;
    int blocks = 0, next = 0;
    while (blocks < 300 && !stopRecording) {  // не дольше 30 с
        if (!(headers[next].dwFlags & WHDR_DONE)) {
            if (WaitForSingleObject(event, 1000) == WAIT_TIMEOUT) break;
            continue;
        }
        double sum = 0;
        int count = headers[next].dwBytesRecorded / 2;
        for (int i = 0; i < count; ++i) {
            float v = data[next][i] / 32768.0f;
            audio.push_back(v);
            sum += v * v;
        }
        float rms = count ? (float)std::sqrt(sum / count) : 0;
        headers[next].dwFlags &= ~WHDR_DONE;
        waveInAddBuffer(mic, &headers[next], sizeof(WAVEHDR));
        next = (next + 1) % BUFFERS;
        overlayLevel(std::min(rms * 12, 1.0f));
        if (++blocks <= 3) {  // первые 0,3 с: замеряем фоновый шум
            noise = std::min(noise, rms);
            continue;
        }
        if (rms > std::max(noise * 3, 0.01f)) {
            speaking = true;
            quiet = 0;
        } else {
            quiet += 0.1f;
        }
        if (speaking && quiet >= 1.2f) break;
        if (!speaking && blocks > 60) break;
    }
    waveInReset(mic);
    for (auto& h : headers) waveInUnprepareHeader(mic, &h, sizeof(WAVEHDR));
    waveInClose(mic);
    CloseHandle(event);
    if (!speaking && !stopRecording) audio.clear();
    return audio;
}

// Whisper на шуме и музыке выдаёт метки вроде [музыка] или (тишина), а не речь.
bool onlyNoiseTags(const std::string& text) {
    std::string rest;
    int depth = 0;
    for (char c : text) {
        if (c == '[' || c == '(') { ++depth; continue; }
        if ((c == ']' || c == ')') && depth > 0) { --depth; continue; }
        if (depth == 0 && !std::strchr(" .,!?-*\u2014\t\r\n", c)) rest += c;
    }
    return rest.empty();
}

std::string recognize(const std::vector<float>& audio) {
    whisper_full_params p = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
    p.language = "ru";
    p.print_progress = p.print_realtime = p.print_timestamps = false;
    p.n_threads = (int)std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
    if (whisper_full(whisper, p, audio.data(), (int)audio.size()) != 0)
        throw std::runtime_error("распознавание не удалось");
    std::string text;
    for (int i = 0; i < whisper_full_n_segments(whisper); ++i)
        text += whisper_full_get_segment_text(whisper, i);
    size_t first = text.find_first_not_of(' ');
    if (first == std::string::npos) return "";
    text = text.substr(first);
    return onlyNoiseTags(text) ? "" : text;
}

void load() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    try {
        LlmConfig config = loadLlmConfig();
#ifdef JARVIS_CUDA
        const std::string name = "ggml-large-v3-turbo-q5_0.bin";  // для видеокарты
#else
        const std::string name = "ggml-small.bin";  // для процессора
#endif
        fs::path model = fs::path("models") / name;
        if (!fs::exists(model)) {
            overlayShow(State::Loading, L"Скачиваю модель распознавания, это несколько минут…");
            fs::create_directories("models");
            fs::path part = model;
            part += ".part";
            std::wstring url = wide("https://huggingface.co/ggerganov/whisper.cpp/resolve/main/" + name);
            if (FAILED(URLDownloadToFileW(nullptr, url.c_str(), part.c_str(), 0, nullptr)) ||
                fs::file_size(part) < 100000000)
                throw std::runtime_error("не удалось скачать модель");
            fs::rename(part, model);
        }
        overlayShow(State::Loading, L"Загружаюсь…");
        whisper = whisper_init_from_file_with_params(model.string().c_str(), whisper_context_default_params());
        if (!whisper) throw std::runtime_error("модель не загрузилась, удалите папку models");
        wchar_t home[MAX_PATH] = L"";
        GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH);
        agent = std::make_unique<Agent>(config, utf8(home));
        ready = true;
        overlayShow(State::Done, L"Джарвис готов. Нажмите Ctrl+J", 2500);
    } catch (const std::exception& e) {
        logLine(std::string("запуск: ") + e.what());
        overlayShow(State::Error, L"Не удалось запуститься: " + wide(e.what()), 15000);
    }
    busy = false;
    CoUninitialize();
}

bool confirm(const std::string& name, const json& args) {
    std::string details = args.dump(2, ' ', false, json::error_handler_t::replace);
    if (details.size() > 1500)
        details = clip(details, 1500) + "\n…\nПоказано начало, всего байт: " + std::to_string(details.size());
    std::wstring text = L"Выполнить это действие?\n\n" + wide(name + "\n" + details);
    // Окно подтверждения тоже должно появиться поверх всего, а не за чужим окном.
    return MessageBoxW(nullptr, text.c_str(), L"Джарвис: подтверждение",
                       MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2 | MB_TOPMOST | MB_SETFOREGROUND) == IDYES;
}

void command() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    try {
        std::vector<float> audio = record();
        recording = false;
        if (audio.size() < RATE / 2) {
            overlayShow(State::Error, L"Ничего не услышал", 2000);
        } else {
            overlayShow(State::Think, L"Распознаю…");
            std::string text = recognize(audio);
            if (text.empty()) {
                overlayShow(State::Error, L"Не разобрал", 2000);
            } else {
                logLine("команда: " + text);
                overlayShow(State::Think, wide(text));
                std::string answer = agent->run(text, confirm, [] { return cancel.load(); });
                overlayShow(State::Done, wide(answer), (int)std::min<size_t>(3000 + answer.size() * 25, 12000));
            }
        }
    } catch (const std::exception& e) {
        logLine(std::string("ошибка: ") + e.what());
        overlayShow(State::Error, L"Ошибка: " + wide(e.what()), 6000);
    }
    recording = false;
    busy = false;
    CoUninitialize();
}

void hotkey() {
    bool expected = false;
    if (ready && busy.compare_exchange_strong(expected, true)) {
        stopRecording = false;
        cancel = false;
        recording = true;
        overlayShow(State::Listen, L"Слушаю…");
        std::thread(command).detach();
    } else if (recording) {
        stopRecording = true;  // второе нажатие: закончить запись
    } else if (ready) {
        cancel = true;  // нажатие во время работы: отменить
        overlayShow(State::Think, L"Отменяю…");
    }
}
}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDPIAware();
    CreateMutexW(nullptr, FALSE, L"JarvisSingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        MessageBoxW(nullptr, L"Джарвис уже запущен.", L"Джарвис", MB_ICONINFORMATION);
        return 1;
    }
    overlayCreate(instance);
    if (!RegisterHotKey(nullptr, 1, MOD_CONTROL | MOD_NOREPEAT, 'J')) {
        MessageBoxW(nullptr, L"Ctrl+J уже занят другой программой.", L"Джарвис",
                    MB_ICONERROR | MB_TOPMOST);
        return 1;
    }
    std::thread(load).detach();
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_HOTKEY) {
            hotkey();
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
