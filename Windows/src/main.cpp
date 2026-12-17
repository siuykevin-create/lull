#include "lull.h"
#include <cwchar>
// Opened at sign-in with /background: straight to the corner of the taskbar, no window.
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR words, int) { return runWindow(instance, words && wcsstr(words, L"/background")); }
