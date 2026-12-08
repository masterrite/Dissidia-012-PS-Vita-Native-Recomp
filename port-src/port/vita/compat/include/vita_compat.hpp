// Forced into every host file of the PS Vita build.
#pragma once
#if defined(__vita__) && defined(__cplusplus)
#include <netinet/in.h>
#ifndef IN6ADDR_ANY_INIT
#define IN6ADDR_ANY_INIT {{{0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0}}}
#endif
inline const struct in6_addr in6addr_any = IN6ADDR_ANY_INIT;
#endif
