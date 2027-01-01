#pragma once
// printf into the log. On the Vita the log is whatever std::cout and std::cerr write (their buffers feed it,
// see platform/vita_platform.cpp); C's stdout and stderr go nowhere, so plain printf output was never seen.
// log_printf formats like printf and writes to std::cout; log_eprintf writes to std::cerr (stderr on a PC).
// The format attribute keeps -Wformat checking every call.
#include <cstdarg>
#include <cstdio>
#include <iostream>

namespace portablekit {

#if defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
inline void log_printf(const char *format, ...) {
    char text[1024];
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(text, sizeof text, format, arguments);
    va_end(arguments);
    std::cout << text << std::flush;
}

#if defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
inline void log_eprintf(const char *format, ...) {
    char text[1024];
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(text, sizeof text, format, arguments);
    va_end(arguments);
    std::cerr << text << std::flush;
}

} // namespace portablekit
