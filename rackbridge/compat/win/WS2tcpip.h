// Ableton Link includes <WS2tcpip.h>; MinGW ships <ws2tcpip.h>. Case-insensitive Windows hosts
// do not care, but the VCV Library cross-compiles for Windows on Linux, where the mixed
// case fails. Used only for Windows builds (Makefile); include_next finds the real header.
#include_next <ws2tcpip.h>
