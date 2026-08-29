#pragma once
// fluidtetris: shared debug logging helper.
// kDebugLog gates internal metric printf output; off in public builds.
#include <cstdio>

constexpr bool kDebugLog = false;
template <class... Args>
inline void dbglog(const char* fmt, Args... args)
{
	if (kDebugLog) { std::printf(fmt, args...); std::fflush(stdout); }
}
