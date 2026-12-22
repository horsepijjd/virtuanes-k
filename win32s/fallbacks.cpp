// VirtuaNES-K specific import replacements for the Win32s build (see imports.txt). The generic
// replacements, the C runtime fix and W32sEntry are in vc6-win32s-runtime (src/w32srt.cpp).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

extern "C" void W32sTrace(const char* format, ...);

// Dialog creation with a trace line (VNESK.LOG) for each dialog, so a template that Win32s
// refuses shows up with its id and error.
extern "C" {

void W32sRegisterControlsFor(HINSTANCE instance);

typedef INT_PTR (WINAPI* DialogBoxParamProc)(HINSTANCE, LPCSTR, HWND, DLGPROC, LPARAM);
typedef HWND (WINAPI* CreateDialogParamProc)(HINSTANCE, LPCSTR, HWND, DLGPROC, LPARAM);

INT_PTR WINAPI W32s_DialogBoxParamA(HINSTANCE instance, LPCSTR name, HWND owner, DLGPROC proc, LPARAM param)
{
	static DialogBoxParamProc real;
	if (!real) real = (DialogBoxParamProc)GetProcAddress(GetModuleHandleA("USER32.DLL"), "DialogBoxParamA");
	W32sRegisterControlsFor(instance);
	W32sTrace("DialogBoxParam %lX instance %08lX", (DWORD)name, (DWORD)instance);
	SetLastError(0);
	INT_PTR result = real(instance, name, owner, proc, param);
	W32sTrace("DialogBoxParam %lX: %ld (error %lu)", (DWORD)name, (long)result, GetLastError());
	return result;
}

HWND WINAPI W32s_CreateDialogParamA(HINSTANCE instance, LPCSTR name, HWND owner, DLGPROC proc, LPARAM param)
{
	static CreateDialogParamProc real;
	if (!real) real = (CreateDialogParamProc)GetProcAddress(GetModuleHandleA("USER32.DLL"), "CreateDialogParamA");
	SetLastError(0);
	W32sRegisterControlsFor(instance);
	HWND result = real(instance, name, owner, proc, param);
	W32sTrace("CreateDialogParam %lX instance %08lX: %08lX (error %lu)", (DWORD)name, (DWORD)instance, (DWORD)result, GetLastError());
	return result;
}

}
