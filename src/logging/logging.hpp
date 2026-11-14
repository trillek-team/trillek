#pragma once

#include <string>

namespace trillek::logging {

// Sends spdlog output to the console and to `log_file` (truncated on start, flushed on every line), and routes Flecs
// log messages through spdlog so Flecs asserts and errors land in the same file, tagged [Flecs]. Call once, first
// thing in main.
void InitLogging(const std::string& log_file);

} // namespace trillek::logging
