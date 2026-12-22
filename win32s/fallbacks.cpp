// Runtime resolution and replacements for imports that Windows NT 3.1 or Win32s 1.25a lack
// (see imports.txt / make-shims.ps1). Compiled with Visual C++ 6.0.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>
#include <stdio.h>

extern "C" {

void W32sTrace(const char* format, ...);

// Called by the generated stubs at the first call of a "dyn" import: stores the real function,
// or the replacement/failure stub, in the import slot and returns it.
FARPROC WINAPI W32sResolve(FARPROC* slot, FARPROC missing, const char* dll, const char* name)
{
	HMODULE module = GetModuleHandleA(dll);
	if (!module) {
		// Win16 shows "cannot find file" boxes for a missing DLL unless asked not to.
		UINT previous = SetErrorMode(SEM_NOOPENFILEERRORBOX | SEM_FAILCRITICALERRORS);
		module = LoadLibraryA(dll);
		SetErrorMode(previous);
	}
	FARPROC found = module ? GetProcAddress(module, name) : NULL;
	// Win32s 1.25a exports the Windows 95 USER32 additions (RegisterClassExA, SetScrollInfo, DrawEdge,
	// GetSysColorBrush ...) as stubs that fail: always use the replacements there.
	DWORD version = GetVersion();
	if ((version & 0x80000000) && LOBYTE(LOWORD(version)) < 4 && !lstrcmpiA(dll, "USER32.DLL")) found = NULL;
	*slot = found ? found : missing;
	W32sTrace("import %s!%s: %s", dll, name, found ? "found" : "replacement");
	return *slot;
}

// ---- kernel32 ---------------------------------------------------------------------------------

LPSTR WINAPI W32s_lstrcpynA(LPSTR dest, LPCSTR src, int length)
{
	if (!dest || length <= 0) return dest;
	int i = 0;
	if (src) for (; i < length - 1 && src[i]; ++i) dest[i] = src[i];
	dest[i] = 0;
	return dest;
}

BOOL WINAPI W32s_GetVersionExA(LPOSVERSIONINFOA info)
{
	if (!info || info->dwOSVersionInfoSize < sizeof(OSVERSIONINFOA)) return FALSE;
	DWORD version = GetVersion();
	info->dwMajorVersion = LOBYTE(LOWORD(version));
	info->dwMinorVersion = HIBYTE(LOWORD(version));
	info->dwBuildNumber = HIWORD(version) & 0x7FFF;
	info->dwPlatformId = !(version & 0x80000000) ? VER_PLATFORM_WIN32_NT :
		info->dwMajorVersion >= 4 ? VER_PLATFORM_WIN32_WINDOWS : VER_PLATFORM_WIN32s;
	if (info->dwPlatformId == VER_PLATFORM_WIN32s) {
		// The Visual C++ 6.0 C runtime's heap (__heap_select in heapinit.c) reserves address space
		// without committing it, which Win32s cannot do: the program would end at startup. Its only
		// way to the plain system heap is "Windows NT 5.0 or later". The only GetVersionEx caller
		// is the C runtime; the program tells Win32s apart with GetVersion().
		info->dwPlatformId = VER_PLATFORM_WIN32_NT;
		info->dwMajorVersion = 5;
		info->dwMinorVersion = 0;
	}
	info->szCSDVersion[0] = 0;
	return TRUE;
}

static int Widen(LPCSTR text, int length, WCHAR* out, int room)
{
	if (length < 0) length = lstrlenA(text) + 1;
	return MultiByteToWideChar(CP_ACP, 0, text, length, out, room);
}

int WINAPI W32s_CompareStringA(LCID locale, DWORD flags, LPCSTR a, int na, LPCSTR b, int nb)
{
	WCHAR wa[512], wb[512];
	int la = Widen(a, na, wa, 512), lb = Widen(b, nb, wb, 512);
	if (la && lb) {
		if (na < 0) --la;
		if (nb < 0) --lb;
		int result = CompareStringW(locale, flags, wa, la, wb, lb);
		if (result) return result;
	}
	char ca[512], cb[512];
	if (na < 0) na = lstrlenA(a);
	if (nb < 0) nb = lstrlenA(b);
	if (na > 511) na = 511;
	if (nb > 511) nb = 511;
	memcpy(ca, a, na); ca[na] = 0;
	memcpy(cb, b, nb); cb[nb] = 0;
	int c = (flags & NORM_IGNORECASE) ? lstrcmpiA(ca, cb) : lstrcmpA(ca, cb);
	return c < 0 ? CSTR_LESS_THAN : c > 0 ? CSTR_GREATER_THAN : CSTR_EQUAL;
}

BOOL WINAPI W32s_GetStringTypeA(LCID, DWORD type, LPCSTR text, int length, LPWORD out)
{
	if (length < 0) length = lstrlenA(text) + 1;
	WCHAR wide[1024];
	if (length > 1024) return FALSE;
	int count = MultiByteToWideChar(CP_ACP, 0, text, length, wide, 1024);
	return count && GetStringTypeW(type, wide, count, out);
}

int WINAPI W32s_LCMapStringA(LCID locale, DWORD flags, LPCSTR src, int length, LPSTR dest, int room)
{
	WCHAR wide[1024], mapped[1024];
	if (length < 0) length = lstrlenA(src) + 1;
	if (length > 1024) return 0;
	int count = MultiByteToWideChar(CP_ACP, 0, src, length, wide, 1024);
	if (!count) return 0;
	if (flags & LCMAP_SORTKEY) return LCMapStringW(locale, flags, wide, count, (LPWSTR)dest, room);
	int done = LCMapStringW(locale, flags, wide, count, mapped, 1024);
	if (!done) {
		// No Unicode tables: ASCII case mapping only.
		if (!room) return length;
		if (room < length) return 0;
		for (int i = 0; i < length; ++i) {
			char c = src[i];
			if ((flags & LCMAP_UPPERCASE) && c >= 'a' && c <= 'z') c -= 32;
			if ((flags & LCMAP_LOWERCASE) && c >= 'A' && c <= 'Z') c += 32;
			dest[i] = c;
		}
		return length;
	}
	return WideCharToMultiByte(CP_ACP, 0, mapped, done, dest, room, NULL, NULL);
}

// Same format as Windows: two hex digits per byte, then the byte sum modulo 256.
BOOL WINAPI W32s_WritePrivateProfileStructA(LPCSTR section, LPCSTR key, LPVOID data, UINT size, LPCSTR file)
{
	if (!data) return WritePrivateProfileStringA(section, key, NULL, file);
	char* text = (char*)LocalAlloc(LMEM_FIXED, size * 2 + 3);
	if (!text) return FALSE;
	static const char digits[] = "0123456789ABCDEF";
	BYTE sum = 0;
	const BYTE* bytes = (const BYTE*)data;
	for (UINT i = 0; i < size; ++i) {
		sum = (BYTE)(sum + bytes[i]);
		text[i * 2] = digits[bytes[i] >> 4];
		text[i * 2 + 1] = digits[bytes[i] & 15];
	}
	text[size * 2] = digits[sum >> 4];
	text[size * 2 + 1] = digits[sum & 15];
	text[size * 2 + 2] = 0;
	BOOL done = WritePrivateProfileStringA(section, key, text, file);
	LocalFree(text);
	return done;
}

static int HexDigit(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	return -1;
}

BOOL WINAPI W32s_GetPrivateProfileStructA(LPCSTR section, LPCSTR key, LPVOID data, UINT size, LPCSTR file)
{
	UINT room = size * 2 + 8;
	char* text = (char*)LocalAlloc(LMEM_FIXED, room);
	if (!text) return FALSE;
	DWORD length = GetPrivateProfileStringA(section, key, "", text, room, file);
	BOOL ok = length == size * 2 + 2;
	BYTE sum = 0;
	BYTE* bytes = (BYTE*)data;
	for (UINT i = 0; ok && i <= size; ++i) {
		int high = HexDigit(text[i * 2]), low = HexDigit(text[i * 2 + 1]);
		if (high < 0 || low < 0) { ok = FALSE; break; }
		BYTE value = (BYTE)(high * 16 + low);
		if (i < size) { bytes[i] = value; sum = (BYTE)(sum + value); }
		else ok = value == sum;
	}
	LocalFree(text);
	return ok;
}

// TRUE when the volume holding path (or the current directory) allows long file names.
BOOL W32sLongNames(LPCSTR path)
{
	char root[4] = "C:\\";
	if (path && path[0] && path[1] == ':') root[0] = path[0];
	else {
		char current[MAX_PATH];
		if (!GetCurrentDirectoryA(MAX_PATH, current) || current[1] != ':') return FALSE;
		root[0] = current[0];
	}
	DWORD length = 0, flags = 0;
	if (!GetVolumeInformationA(root, NULL, 0, NULL, &length, &flags, NULL, 0)) return FALSE;
	return length > 12;
}

// ---- diagnostics ------------------------------------------------------------------------------
// [Win32s] Trace=1 in VNESK.INI appends checkpoints and crashes to VNESK.LOG next to the program.

static char tracePath[MAX_PATH];
static int traceEnabled = -1;

static void TraceInit()
{
	if (traceEnabled >= 0) return;
	char dir[MAX_PATH], ini[MAX_PATH];
	DWORD n = GetModuleFileNameA(NULL, dir, MAX_PATH);
	while (n && dir[n - 1] != '\\') --n;
	dir[n] = 0;
	lstrcpyA(ini, dir); lstrcatA(ini, "VNESK.INI");
	lstrcpyA(tracePath, dir); lstrcatA(tracePath, "VNESK.LOG");
	traceEnabled = GetPrivateProfileIntA("Win32s", "Trace", 0, ini);
}

void W32sTrace(const char* format, ...)
{
	TraceInit();
	if (!traceEnabled) return;
	char line[600];
	va_list args;
	va_start(args, format);
	wvsprintfA(line, format, args);
	va_end(args);
	char stamped[640];
	wsprintfA(stamped, "%lu %s\r\n", GetTickCount(), line);
	HANDLE file = CreateFileA(tracePath, GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if (file == INVALID_HANDLE_VALUE) return;
	SetFilePointer(file, 0, NULL, FILE_END);
	DWORD written;
	WriteFile(file, stamped, lstrlenA(stamped), &written, NULL);
	CloseHandle(file);
}

static LONG WINAPI Crash(EXCEPTION_POINTERS* info)
{
	W32sTrace("crash: code %08lX at %08lX (module base %08lX) eax=%08lX ebx=%08lX ecx=%08lX edx=%08lX esi=%08lX edi=%08lX esp=%08lX",
	          info->ExceptionRecord->ExceptionCode, (DWORD)info->ExceptionRecord->ExceptionAddress, (DWORD)GetModuleHandleA(NULL),
	          info->ContextRecord->Eax, info->ContextRecord->Ebx, info->ContextRecord->Ecx, info->ContextRecord->Edx,
	          info->ContextRecord->Esi, info->ContextRecord->Edi, info->ContextRecord->Esp);
	return EXCEPTION_CONTINUE_SEARCH;
}

// Entry point of the Win32s build (/ENTRY:W32sEntry): the crash filter is in place before the C
// runtime and the static constructors run.
void WinMainCRTStartup(void);
void __stdcall W32sEntry(void)
{
	SetUnhandledExceptionFilter(Crash);
	W32sTrace("start: version %08lX, base %08lX", GetVersion(), (DWORD)GetModuleHandleA(NULL));
	WinMainCRTStartup();
}

// ---- user32 -----------------------------------------------------------------------------------

int WINAPI W32s_SetScrollInfo(HWND window, int bar, LPCSCROLLINFO info, BOOL redraw)
{
	if (info->fMask & SIF_RANGE) {
		int top = info->nMax;
		if ((info->fMask & SIF_PAGE) && info->nPage) top -= (int)info->nPage - 1;
		if (top < info->nMin) top = info->nMin;
		SetScrollRange(window, bar, info->nMin, top, FALSE);
	}
	if (info->fMask & SIF_POS) SetScrollPos(window, bar, info->nPos, FALSE);
	if (redraw) {
		int low, high;
		GetScrollRange(window, bar, &low, &high);
		SetScrollRange(window, bar, low, high, TRUE);
	}
	return GetScrollPos(window, bar);
}

BOOL WINAPI W32s_GetScrollInfo(HWND window, int bar, LPSCROLLINFO info)
{
	int low = 0, high = 0;
	GetScrollRange(window, bar, &low, &high);
	if (info->fMask & SIF_RANGE) { info->nMin = low; info->nMax = high; }
	if (info->fMask & SIF_PAGE) info->nPage = 0;
	if (info->fMask & SIF_POS) info->nPos = GetScrollPos(window, bar);
	if (info->fMask & SIF_TRACKPOS) info->nTrackPos = GetScrollPos(window, bar);
	return TRUE;
}

ATOM WINAPI W32s_RegisterClassExA(CONST WNDCLASSEXA* ex)
{
	WNDCLASSA wc;
	wc.style = ex->style;
	wc.lpfnWndProc = ex->lpfnWndProc;
	wc.cbClsExtra = ex->cbClsExtra;
	wc.cbWndExtra = ex->cbWndExtra;
	wc.hInstance = ex->hInstance;
	wc.hIcon = ex->hIcon;
	wc.hCursor = ex->hCursor;
	wc.hbrBackground = ex->hbrBackground;
	wc.lpszMenuName = ex->lpszMenuName;
	wc.lpszClassName = ex->lpszClassName;
	return RegisterClassA(&wc);
}

static void Line(HDC dc, int x1, int y1, int x2, int y2, int color)
{
	HPEN pen = CreatePen(PS_SOLID, 1, GetSysColor(color));
	HGDIOBJ old = SelectObject(dc, pen);
	MoveToEx(dc, x1, y1, NULL);
	LineTo(dc, x2, y2);
	SelectObject(dc, old);
	DeleteObject(pen);
}

// Two-pixel 3D edges as Windows 95 draws them, with the colors Windows 3.1 has.
BOOL WINAPI W32s_DrawEdge(HDC dc, LPRECT rect, UINT edge, UINT flags)
{
	RECT r = *rect;
	for (int pass = 0; pass < 2; ++pass) {
		UINT part = pass == 0 ? (edge & (BDR_RAISEDOUTER | BDR_SUNKENOUTER)) : (edge & (BDR_RAISEDINNER | BDR_SUNKENINNER));
		if (part) {
			bool raised = (part & (BDR_RAISEDOUTER | BDR_RAISEDINNER)) != 0;
			int light = raised ? (pass ? COLOR_BTNFACE : COLOR_BTNHIGHLIGHT) : (pass ? COLOR_WINDOWFRAME : COLOR_BTNSHADOW);
			int dark = raised ? (pass ? COLOR_BTNSHADOW : COLOR_WINDOWFRAME) : (pass ? COLOR_BTNFACE : COLOR_BTNHIGHLIGHT);
			if (!raised && pass == 0) { light = COLOR_BTNSHADOW; dark = COLOR_BTNHIGHLIGHT; }
			if (!raised && pass == 1) { light = COLOR_WINDOWFRAME; dark = COLOR_BTNFACE; }
			if (flags & BF_TOP) Line(dc, r.left, r.top, r.right - 1, r.top, light);
			if (flags & BF_LEFT) Line(dc, r.left, r.top, r.left, r.bottom - 1, light);
			if (flags & BF_BOTTOM) Line(dc, r.left, r.bottom - 1, r.right, r.bottom - 1, dark);
			if (flags & BF_RIGHT) Line(dc, r.right - 1, r.top, r.right - 1, r.bottom, dark);
			if (flags & BF_LEFT) ++r.left;
			if (flags & BF_TOP) ++r.top;
			if (flags & BF_RIGHT) --r.right;
			if (flags & BF_BOTTOM) --r.bottom;
		}
	}
	if (flags & BF_MIDDLE) {
		HBRUSH brush = CreateSolidBrush(GetSysColor(COLOR_BTNFACE));
		FillRect(dc, &r, brush);
		DeleteObject(brush);
	}
	if (flags & BF_ADJUST) *rect = r;
	return TRUE;
}

// Brushes owned by the system on Windows 95: never deleted by the caller.
HBRUSH WINAPI W32s_GetSysColorBrush(int index)
{
	static HBRUSH brushes[32];
	static COLORREF colors[32];
	if (index < 0 || index >= 32) return NULL;
	COLORREF color = GetSysColor(index);
	if (!brushes[index] || colors[index] != color) {
		if (brushes[index]) DeleteObject(brushes[index]);
		brushes[index] = CreateSolidBrush(color);
		colors[index] = color;
	}
	return brushes[index];
}

// ---- gdi32 ------------------------------------------------------------------------------------

// AnimatePalette only changes the hardware palette; on displays without one, keep the logical
// palette's entries current as well (the GDI video code reads them for the 8-bit frames).
BOOL WINAPI W32s_AnimatePalette(HPALETTE palette, UINT start, UINT count, CONST PALETTEENTRY* entries)
{
	typedef BOOL (WINAPI* Animate)(HPALETTE, UINT, UINT, CONST PALETTEENTRY*);
	static Animate real = NULL;
	if (!real) real = (Animate)GetProcAddress(GetModuleHandleA("GDI32.DLL"), "AnimatePalette");
	BOOL done = real ? real(palette, start, count, entries) : FALSE;
	HDC screen = GetDC(NULL);
	bool hardware = (GetDeviceCaps(screen, RASTERCAPS) & RC_PALETTE) != 0;
	ReleaseDC(NULL, screen);
	if (!hardware) done = SetPaletteEntries(palette, start, count, entries) != 0;
	return done;
}

// ---- shlwapi ----------------------------------------------------------------------------------

static bool Slash(char c) { return c == '\\' || c == '/'; }

LPSTR WINAPI W32s_PathFindExtensionA(LPCSTR path)
{
	LPCSTR dot = NULL;
	for (LPCSTR p = path; *p; p = CharNextA(p)) {
		if (*p == '.') dot = p;
		else if (Slash(*p) || *p == ' ') dot = NULL;
	}
	return (LPSTR)(dot ? dot : path + lstrlenA(path));
}

BOOL WINAPI W32s_PathIsRelativeA(LPCSTR path)
{
	if (!path || !*path) return TRUE;
	if (Slash(path[0])) return FALSE;
	if (path[0] && path[1] == ':') return FALSE;
	return TRUE;
}

void WINAPI W32s_PathUnquoteSpacesA(LPSTR path)
{
	int length = lstrlenA(path);
	if (length >= 2 && path[0] == '"' && path[length - 1] == '"') {
		memmove(path, path + 1, length - 2);
		path[length - 2] = 0;
	}
}

// Removes "." and ".." segments. dest receives at most MAX_PATH characters.
BOOL WINAPI W32s_PathCanonicalizeA(LPSTR dest, LPCSTR src)
{
	char out[MAX_PATH];
	int n = 0, root = 0;
	if (src[0] && src[1] == ':') { out[0] = src[0]; out[1] = ':'; n = 2; src += 2; }
	if (Slash(src[0]) && Slash(src[1])) { out[n++] = '\\'; out[n++] = '\\'; src += 2; }
	else if (Slash(src[0])) { out[n++] = '\\'; ++src; }
	root = n;
	while (*src) {
		const char* end = src;
		while (*end && !Slash(*end)) ++end;
		int length = (int)(end - src);
		if (length == 1 && src[0] == '.') {
		} else if (length == 2 && src[0] == '.' && src[1] == '.') {
			if (n > root) {
				--n;
				while (n > root && out[n - 1] != '\\') --n;
			}
		} else if (length) {
			if (n + length + 1 >= MAX_PATH) return FALSE;
			memcpy(out + n, src, length);
			n += length;
			if (*end) out[n++] = '\\';
		}
		src = *end ? end + 1 : end;
	}
	if (n > root && out[n - 1] == '\\' && n - 1 >= root && n > 3) {
		// keep the trailing backslash only when the source had one
	}
	out[n] = 0;
	if (!n) { out[0] = '\\'; out[1] = 0; }
	lstrcpyA(dest, out);
	return TRUE;
}

BOOL WINAPI W32s_PathAppendA(LPSTR path, LPCSTR more)
{
	if (!more) return FALSE;
	while (Slash(*more)) ++more;
	int length = lstrlenA(path);
	if (length + lstrlenA(more) + 2 > MAX_PATH) return FALSE;
	if (length && !Slash(path[length - 1]) && *more) { path[length++] = '\\'; path[length] = 0; }
	lstrcatA(path, more);
	char temp[MAX_PATH];
	if (!W32s_PathCanonicalizeA(temp, path)) return FALSE;
	lstrcpyA(path, temp);
	return TRUE;
}

}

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
