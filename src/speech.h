#pragma once
#include <functional>
#include <string>

// Озвучивает текст голосом Windows (нейроголоса Windows 10/11, есть русские). Блокирует, пока не договорит
// или пока cancelled() не вернёт true. level получает громкость речи 0..1: по ней дышит сфера.
// Возвращает false, если озвучить не получилось (тогда ответ просто остаётся текстом).
bool speak(const std::string& text, double rate, const std::string& voiceName,
           const std::function<bool()>& cancelled, const std::function<void(float)>& level);

// Убирает из ответа разметку, ссылки и код, режет до разумной длины.
std::string speakable(const std::string& answer);
