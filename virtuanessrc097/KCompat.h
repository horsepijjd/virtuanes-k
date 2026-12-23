#ifndef VIRTUANES_K_COMPAT_H
#define VIRTUANES_K_COMPAT_H

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#ifndef GWLP_USERDATA
#define GWLP_USERDATA GWL_USERDATA
#define GWLP_WNDPROC GWL_WNDPROC
#define SetWindowLongPtr SetWindowLong
#define GetWindowLongPtr GetWindowLong
typedef LONG LONG_PTR;
#endif

#if _MSC_VER <= 1200
typedef BOOL KDialogResult;
#else
typedef INT_PTR KDialogResult;
#endif

#ifndef SecureZeroMemory
static __inline void KSecureZeroMemory(void* memory, size_t size) { volatile unsigned char* p = (volatile unsigned char*)memory; while (size--) *p++ = 0; }
#define SecureZeroMemory(memory, size) KSecureZeroMemory((memory), (size))
#endif

#ifndef INVALID_FILE_ATTRIBUTES
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
#endif

// File names. Windows NT 3.1's FAT and Windows 3.1 only have 8.3 names, so the Win32s build uses
// short ones (Windows 3.1 would silently truncate the long names, NT 3.1 refuses them).
#ifdef VNK_W32S
#define VNK_INI_FILE "VNESK.INI"
#define VNK_GAMEOPTION_FILE "GAMEOPT.INI"
#define VNK_ROMCACHE_FILE "ROMLIST.CAC"
#define VNK_KAILLERA_SHORT "KAILLERA.DLL"
#ifdef __cplusplus
extern "C"
#endif
BOOL W32sLongNames(LPCSTR path);   // TRUE when the volume holding path supports long names
#ifdef __cplusplus
extern "C"
#endif
void W32sTrace(const char* format, ...);   // [Win32s] Trace=1 in VNESK.INI: VNESK.LOG
#define W32S_TRACE(text) W32sTrace text
#define W32S_TIMED_BEGIN w32sTimedStart = timeGetTime();
#define W32S_TIMED_END(total) total += timeGetTime() - w32sTimedStart;
#else
#define VNK_INI_FILE "VirtuaNES.ini"
#define VNK_GAMEOPTION_FILE "GameOption.ini"
#define VNK_ROMCACHE_FILE "rom-list.cache"
#define W32S_TRACE(text)
#define W32S_TIMED_BEGIN
#define W32S_TIMED_END(total)
#endif

#endif
