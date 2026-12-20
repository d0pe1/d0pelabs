// Ableton Link includes <Windows.h>; MinGW ships <windows.h>. Case-insensitive Windows hosts
// do not care, but the VCV Library cross-compiles for Windows on Linux, where the mixed
// case fails. Used only for Windows builds (Makefile); include_next finds the real header.
#include_next <windows.h>

// Link names its threads with SetThreadDescription (Windows 10 1607+). Older MinGW headers
// and import libraries don't declare it, so look it up at run time instead: it builds with
// any MinGW, and on a Windows without it the thread just stays unnamed.
#ifndef D0PE_SET_THREAD_DESCRIPTION
#define D0PE_SET_THREAD_DESCRIPTION
static inline HRESULT d0pe_SetThreadDescription(HANDLE thread, PCWSTR name) {
	typedef HRESULT(WINAPI * Fn)(HANDLE, PCWSTR);
	static Fn fn = (Fn)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadDescription");
	return fn ? fn(thread, name) : E_NOTIMPL;
}
#define SetThreadDescription d0pe_SetThreadDescription
#endif
