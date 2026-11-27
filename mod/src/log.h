// Thread-safe file logger: <game>/DualSenseRDR1.log
#pragma once

#include <cstdarg>
#include <string>

namespace dsr1::log {

void open(const std::wstring& path);
void close();
void write(const char* level, const char* fmt, ...);
void set_debug(bool on);
bool debug_enabled();

}  // namespace dsr1::log

#define LOGI(...) ::dsr1::log::write("INFO", __VA_ARGS__)
#define LOGW(...) ::dsr1::log::write("WARN", __VA_ARGS__)
#define LOGE(...) ::dsr1::log::write("ERROR", __VA_ARGS__)
#define LOGD(...) do { if (::dsr1::log::debug_enabled()) ::dsr1::log::write("DEBUG", __VA_ARGS__); } while (0)
