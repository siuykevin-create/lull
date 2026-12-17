// What Narrator and other screen readers see.
#pragma once
#include "lull.h"
#include <oleacc.h>
#include <string>

struct AccessPart {
    std::wstring name, value, action;
    long role = 0, state = 0;
    RECT place{};                                      // on the screen
};
struct AccessSource {
    virtual int partCount() = 0;                       // parts are numbered from 1
    virtual AccessPart part(int id) = 0;
    virtual int partAt(POINT onScreen) = 0;            // 0 if none
    virtual int focusedPart() = 0;
    virtual void pressPart(int id) = 0;
    virtual void setPart(int id, float value) = 0;
    virtual void focusPart(int id) = 0;
};
IAccessible *accessFor(HWND window, AccessSource *source);
void accessGone();                                     // the window has closed
