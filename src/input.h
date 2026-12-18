#pragma once
#include <functional>
#include <string>
#include <windows.h>

void inputCreate(HINSTANCE instance);
// Только из потока интерфейса. onSubmit вызывается там же после Enter.
void inputShow(std::function<void(const std::wstring&)> onSubmit);
void inputHide();
bool inputVisible();
