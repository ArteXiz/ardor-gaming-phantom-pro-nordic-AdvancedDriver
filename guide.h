#pragma once

#define IDD_STAR_GUIDE 401
#define ID_GUIDE_OPEN 402
#define ID_GUIDE_LATER 403
#define ID_GUIDE_DONE 404
#define IMG_REPOSITORY 30
#define IMG_PENDING 31
#define IMG_STARRED 32

#ifndef RC_INVOKED
#include <windows.h>

namespace guide {
enum class Result { closed, later, done, failed };
Result show(HWND owner, int forcedTheme);
bool selfTest(HWND owner);
}
#endif
