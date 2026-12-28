#pragma once

#include <string>

namespace SleepBookSync {
// Runs once after the reader has closed and the sleep screen has been drawn.
// The caller supplies Wi-Fi setup so progress can be mapped before Wi-Fi uses heap.
// wakeRequested is polled between and during requests; once true, the rest waits for the next sleep.
void run(const std::string& path, bool progressSafe, bool (*ensureConnected)(void*), bool (*wakeRequested)(void*),
         void* context);
}  // namespace SleepBookSync
