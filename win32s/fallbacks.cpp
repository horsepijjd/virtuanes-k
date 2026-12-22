// Runtime resolution and replacements for imports that Windows NT 3.1 or Win32s 1.25a lack
// (see imports.txt / make-shims.ps1). Compiled with Visual C++ 6.0.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>
#include <stdio.h>

extern "C" {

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
	*slot = found ? found : missing;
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
