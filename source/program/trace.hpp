#pragma once
/* Record/static builds for nx2-flow: a line straight to nx2-flow's log.txt (svcOutputDebugString; the game's threads wait
   for it to be on the card), with no file system in between. Nothing in other builds. */
#ifdef EXL_STATIC_HOOKS
#include <cstdio>
#include "lib.hpp"
#define MMSP_TRACE(...) do { char _l[256]; int _k = snprintf(_l, sizeof _l, "[mmsp_rec] " __VA_ARGS__); \
    if (_k > 0) svcOutputDebugString(_l, _k < (int)sizeof _l ? _k : (int)sizeof _l - 1); } while (0)
#else
#define MMSP_TRACE(...) do {} while (0)
#endif
