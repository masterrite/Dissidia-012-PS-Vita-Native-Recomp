// PS Vita: no dynamic loading. The game's code and its overlays are linked
// into the program (PORTABLEKIT_STATIC_OVERLAYS); these always fail.
#pragma once
#define RTLD_NOW 2
#define RTLD_LOCAL 0
#define RTLD_LAZY 1
#ifdef __cplusplus
extern "C" {
#endif
static inline void *dlopen(const char *, int) { return 0; }
static inline void *dlsym(void *, const char *) { return 0; }
static inline int dlclose(void *) { return 0; }
static inline const char *dlerror(void) { return "dynamic loading is not available on the PS Vita"; }
#ifdef __cplusplus
}
#endif
