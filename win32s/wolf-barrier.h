/* Forced into every wolfSSL source of the Win32s build (win32s/wolfssl.ps1).
   wolfSSL's portable compiler barrier is a volatile local byte. VC6 at /O2 mishandles it inside the
   inlined ForceZero(): the word loop takes its count from the barrier byte's stack slot and stores
   nothing, so ForceZero() leaves secrets in memory and spins for as long as the stack garbage says
   (14 s per X25519 key on Windows for Workgroups 3.11, which made every TLS handshake time out).
   A call to a function in another object (w32sws.c) is a barrier VC6 cannot see through. */
#ifndef VNK_W32S_WOLF_BARRIER_H
#define VNK_W32S_WOLF_BARRIER_H
#ifdef __cplusplus
extern "C"
#endif
void __cdecl W32sWolfBarrier(const void *memory);
#define WC_BARRIER() W32sWolfBarrier(0)
#define WC_BARRIER_DATA(ptr) W32sWolfBarrier(ptr)
#endif
