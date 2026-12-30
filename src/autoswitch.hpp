// Tray icon + game watcher. Minimise hides to tray; the tray menu holds the auto-switch toggle.
#pragma once
#include "util.hpp"
#include <functional>
namespace bc {
using SubmitJob = std::function<bool(std::function<void()>)>;
bool AutoSwitch_WakeHidden(const wchar_t* windowClass);   // true: a tray instance was shown, exit this one
void AutoSwitch_Init(HWND hwnd);
bool AutoSwitch_Message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, const SubmitJob& submit, LRESULT& result);
}
