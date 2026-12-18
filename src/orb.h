// Рендер сферы Джарвиса: чистый C++ без Windows, считает пиксели с аддитивным свечением.
#pragma once
#include <cstdint>

constexpr int ORB_W = 600, ORB_H = 400;      // размер кадра
constexpr float ORB_CX = 300, ORB_CY = 160;  // центр сферы в кадре

enum class OrbMode { Loading, Listen, Think, Done, Error, Speak };

void orbReset(unsigned seed);                           // новая сессия: новая случайная форма
void orbUpdate(float dt, OrbMode mode, float level);    // dt в секундах, level 0..1 (голос или речь)
void orbRender(uint32_t* bgra);                         // ORB_W*ORB_H, прозрачность premultiplied
