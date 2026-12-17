#pragma once
#include <functional>
#include <string>
#include <vector>
#include "tools.h"

class Agent {
public:
    Agent(std::string apiKey, std::string home) : key(std::move(apiKey)), home(std::move(home)) {}
    std::string run(const std::string& text,
                    const std::function<bool(const std::string&, const json&)>& confirm,
                    const std::function<bool()>& cancelled);

private:
    json request(const json& messages);
    std::string key, home;
    std::vector<json> history;  // короткая память диалога: только реплики
};
