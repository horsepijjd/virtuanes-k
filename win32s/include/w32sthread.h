// Cooperative threads for the Win32s / Windows NT 3.1 build (win32s/thread.cpp).
// Win32s has no threads, so the netplay workers (KNet.cpp, KUdp.cpp) run as coroutines on their
// own stacks. They give the processor back whenever they would wait: in select(), Sleep() and
// WaitForSingleObject(), which this header redirects. The main program runs the coroutines from
// the same calls and from its message loops (W32sThreadsRun).
// Include after the system headers, only in files whose threads should become coroutines.
#ifndef VNK_W32S_THREAD_H
#define VNK_W32S_THREAD_H

#include <windows.h>
#include <winsock.h>

#ifdef __cplusplus
extern "C" {
#endif

unsigned long W32sBeginThread(void* security, unsigned stack, unsigned (__stdcall* start)(void*),
                              void* argument, unsigned flags, unsigned* id);
DWORD W32sWaitForSingleObject(HANDLE handle, DWORD ms);
BOOL W32sCloseHandle(HANDLE handle);
void W32sSleep(DWORD ms);
int W32sSelect(int nfds, fd_set* reads, fd_set* writes, fd_set* errors, const struct timeval* timeout);
// Runs the coroutines that are ready, again and again for up to ms (at least one pass).
// Does nothing inside a coroutine.
void W32sThreadsRun(DWORD ms);
// TRUE while coroutines exist (the message loops then poll instead of waiting for messages).
BOOL W32sThreadsActive(void);

#ifdef __cplusplus
}
#endif

#define _beginthreadex W32sBeginThread
#define WaitForSingleObject W32sWaitForSingleObject
#define CloseHandle W32sCloseHandle
#define Sleep W32sSleep
#define select W32sSelect

#endif
