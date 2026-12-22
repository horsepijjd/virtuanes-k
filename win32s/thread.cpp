// Cooperative threads (coroutines) for the Win32s / Windows NT 3.1 build; see include/w32sthread.h.
// A switch saves the callee-saved registers and the thread information block's exception list
// and stack bounds (fs:[0], fs:[4], fs:[8]), so C++ exceptions and stack checks work on every
// stack. Only the main stack schedules; coroutines always switch back to it.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winsock.h>
#include <mmsystem.h>
#include <stdlib.h>
#include <vector>

namespace {

struct Coroutine {
	DWORD magic;
	void* esp;
	BYTE* stack;
	unsigned (__stdcall* start)(void*);
	void* argument;
	DWORD wake;          // timeGetTime() before which it is not run
	bool finished, closed;
};

const DWORD Magic = 0x57335354;   // "TS3W"
const DWORD StackSize = 512 * 1024;

std::vector<Coroutine*> coroutines;
Coroutine* current = NULL;
void* mainEsp = NULL;

__declspec(naked) void __stdcall Switch(void** save, void* next)
{
	__asm {
		push ebp
		push ebx
		push esi
		push edi
		push dword ptr fs:[0]
		push dword ptr fs:[4]
		push dword ptr fs:[8]
		mov eax, [esp + 32]
		mov [eax], esp
		mov esp, [esp + 36]
		pop dword ptr fs:[8]
		pop dword ptr fs:[4]
		pop dword ptr fs:[0]
		pop edi
		pop esi
		pop ebx
		pop ebp
		ret 8
	}
}

void CoYield(DWORD ms)
{
	Coroutine* self = current;
	self->wake = timeGetTime() + ms;
	Switch(&self->esp, mainEsp);
}

void __cdecl Entry()
{
	Coroutine* self = current;
	self->start(self->argument);
	self->finished = true;
	Switch(&self->esp, mainEsp);
	// never resumed
}

bool IsCoroutine(HANDLE handle)
{
	for (size_t i = 0; i < coroutines.size(); ++i)
		if (coroutines[i] == (Coroutine*)handle) return true;
	return false;
}

void Remove(Coroutine* c)
{
	for (size_t i = 0; i < coroutines.size(); ++i) {
		if (coroutines[i] == c) { coroutines.erase(coroutines.begin() + i); break; }
	}
	VirtualFree(c->stack, 0, MEM_RELEASE);
	delete c;
}

// Exactly one pass over the coroutines that are due.
void RunOnce()
{
	if (current) return;
	DWORD now = timeGetTime();
	for (size_t i = 0; i < coroutines.size(); ++i) {
		Coroutine* c = coroutines[i];
		if (c->finished || (LONG)(c->wake - now) > 0) continue;
		current = c;
		Switch(&mainEsp, c->esp);
		current = NULL;
		if (c->finished && c->closed) { Remove(c); --i; }
	}
}

}

extern "C" {

BOOL W32sThreadsActive(void);

unsigned long W32sBeginThread(void*, unsigned, unsigned (__stdcall* start)(void*), void* argument, unsigned, unsigned* id)
{
	Coroutine* c = new Coroutine;
	c->magic = Magic;
	c->stack = (BYTE*)VirtualAlloc(NULL, StackSize, MEM_COMMIT, PAGE_READWRITE);
	if (!c->stack) { delete c; return 0; }
	c->start = start;
	c->argument = argument;
	c->wake = 0;
	c->finished = c->closed = false;
	DWORD* top = (DWORD*)(c->stack + StackSize);
	*--top = 0;                       // return address of Entry (never used)
	*--top = 0;                       // Switch's two arguments, popped by its ret 8
	*--top = 0;
	*--top = (DWORD)(void*)Entry;     // Switch returns here
	*--top = 0;                       // ebp
	*--top = 0;                       // ebx
	*--top = 0;                       // esi
	*--top = 0;                       // edi
	*--top = 0xFFFFFFFF;              // fs:[0]: end of the exception handler chain
	*--top = (DWORD)(c->stack + StackSize);   // fs:[4]: stack base
	*--top = (DWORD)c->stack;                 // fs:[8]: stack limit
	c->esp = top;
	coroutines.push_back(c);
	if (id) *id = (unsigned)coroutines.size();
	return (unsigned long)c;
}

DWORD W32sWaitForSingleObject(HANDLE handle, DWORD ms)
{
	if (!IsCoroutine(handle)) {
#undef WaitForSingleObject
		return WaitForSingleObject(handle, ms);
	}
	Coroutine* c = (Coroutine*)handle;
	DWORD started = timeGetTime();
	while (!c->finished) {
		if (ms != INFINITE && timeGetTime() - started >= ms) return WAIT_TIMEOUT;
		if (current) CoYield(1);
		else {
			RunOnce();
			MSG msg;
			PeekMessage(&msg, NULL, 0, 0, PM_NOREMOVE);   // lets Windows 3.1 and Winsock run
		}
	}
	return WAIT_OBJECT_0;
}

BOOL W32sCloseHandle(HANDLE handle)
{
	if (!IsCoroutine(handle)) {
#undef CloseHandle
		return CloseHandle(handle);
	}
	Coroutine* c = (Coroutine*)handle;
	c->closed = true;
	if (c->finished && c != current) Remove(c);
	return TRUE;
}

void W32sSleep(DWORD ms)
{
	if (current) { CoYield(ms); return; }
	DWORD started = timeGetTime();
	do {
		RunOnce();
		MSG msg;
		PeekMessage(&msg, NULL, 0, 0, PM_NOREMOVE);
	} while (timeGetTime() - started < ms && !coroutines.empty());
	if (coroutines.empty()) {
		DWORD spent = timeGetTime() - started;
#undef Sleep
		if (spent < ms) Sleep(ms - spent);
	}
}

int W32sSelect(int nfds, fd_set* reads, fd_set* writes, fd_set* errors, const struct timeval* timeout)
{
	DWORD limit = timeout ? timeout->tv_sec * 1000 + timeout->tv_usec / 1000 : INFINITE;
	fd_set r, w, e;
	DWORD started = timeGetTime();
	for (;;) {
		if (reads) r = *reads;
		if (writes) w = *writes;
		if (errors) e = *errors;
		struct timeval zero = { 0, 0 };
#undef select
		int ready = select(nfds, reads ? &r : NULL, writes ? &w : NULL, errors ? &e : NULL, &zero);
		if (ready != 0 || (limit != INFINITE && timeGetTime() - started >= limit)) {
			if (ready >= 0) {
				if (reads) *reads = r;
				if (writes) *writes = w;
				if (errors) *errors = e;
			}
			return ready;
		}
		if (current) CoYield(1);
		else {
			RunOnce();
			MSG msg;
			PeekMessage(&msg, NULL, 0, 0, PM_NOREMOVE);
		}
	}
}

void W32sThreadsRun(DWORD ms)
{
	DWORD started = timeGetTime();
	do RunOnce(); while (!current && W32sThreadsActive() && timeGetTime() - started < ms);
}

BOOL W32sThreadsActive(void)
{
	for (size_t i = 0; i < coroutines.size(); ++i)
		if (!coroutines[i]->finished) return TRUE;
	return FALSE;
}

}
