#pragma once

// Host-test stand-in for lib/Logging/Logging.h: print, do not talk to serial.
#include <cstdarg>
#include <cstdio>

#define LOG_ERR(tag, fmt, ...) std::printf("[ERR %s] " fmt "\n", tag, ##__VA_ARGS__)
#define LOG_INF(tag, fmt, ...) std::printf("[INF %s] " fmt "\n", tag, ##__VA_ARGS__)
#define LOG_DBG(tag, fmt, ...) ((void)0)
