#pragma once
#include <string>
#include <windows.h>

enum class State { Loading, Listen, Think, Done, Error, Speak };  // порядок совпадает с OrbMode

void overlayCreate(HINSTANCE instance);
// Можно вызывать из любого потока. hideAfterMs = 0: не прятать.
void overlayShow(State state, const std::wstring& caption, int hideAfterMs = 0);
void overlayLevel(float level);
void overlayHide();  // из любого потока
