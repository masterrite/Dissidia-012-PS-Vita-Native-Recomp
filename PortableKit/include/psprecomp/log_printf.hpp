#pragma once
// Graphics test 166: printf into the log. On the Vita the log is what
// std::cout and std::cerr write (their buffers are the log's,
// platform/vita_platform.cpp); C's stdout and stderr go nowhere, so a printf
// or fprintf(stderr) there was never seen (35 printf calls in sound, movie,
// camera and loading code, and three fprintf(stderr)). log_printf formats as
// printf does and writes to std::cout; log_eprintf, to std::cerr (on a PC
// stderr, as before). The format attribute keeps -Wformat checking each call.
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
