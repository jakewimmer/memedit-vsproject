#ifndef STDAFX_H
#define STDAFX_H

// stdafx.h : include file for standard system include files,
// or project specific include files that are used frequently, but
// are changed infrequently
//

#include "targetver.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN             // Exclude rarely-used stuff from Windows headers
// Windows Header Files
#include <windows.h>
#endif
#include <string>
#include <vector>
#include <memory>
#include <utility>
#include <map>
#include <algorithm>
#include "log.h"
#include "debug.h"
#include "options.h"

// reference additional headers your program requires here

#endif
