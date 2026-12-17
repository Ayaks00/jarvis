#pragma once
#include <functional>
#include <windows.h>
#include <winhttp.h>
#include <string>
#include <vector>
#include "tools.h"

// Любой OpenAI-совместимый сервер: OpenAI, DeepSeek, OpenRouter, Groq, Ollama и т.д.
struct LlmConfig {
    std::wstring host, path;  // path уже включает /chat/completions
    INTERNET_PORT port = 443;
    bool secure = true;
    std::string key, model;
};

// Читает .env и собирает настройки. Бросает исключение с понятным текстом.
LlmConfig loadLlmConfig();

class Agent {
public:
    Agent(LlmConfig config, std::string home) : cfg(std::move(config)), home(std::move(home)) {}
    std::string run(const std::string& text,
                    const std::function<bool(const std::string&, const json&)>& confirm,
                    const std::function<bool()>& cancelled);

private:
    json request(const json& messages);
    LlmConfig cfg;
    std::string home;
    std::vector<json> history;  // короткая память диалога: только реплики
};
