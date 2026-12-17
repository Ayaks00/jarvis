#pragma once
#include <string>
#include <nlohmann/json.hpp>

using json = nlohmann::json;

json toolSchemas();
// sawData: в этом запросе модель уже читала файлы или вывод команд.
bool needsConfirm(const std::string& name, const json& args, bool sawData);
std::string runTool(const std::string& name, const json& args);
