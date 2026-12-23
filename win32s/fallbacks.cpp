// VirtuaNES-K specific import replacements for the Win32s build (see imports.txt). The generic
// replacements, the C runtime fix and W32sEntry are in vc6-win32s-runtime (src/w32srt.cpp).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>

extern "C" void W32sTrace(const char* format, ...);

// ---- Small GUI ---------------------------------------------------------------------------------
// [Win32s] SmallGUI=1 in VNESK.INI (Option > Small GUI): every dialog uses "Small Fonts" at the
// largest size that makes it fit 320x240 (or the screen, if smaller). Dialog templates are in
// dialog units, so the whole layout shrinks with the font. Without the key it is on when the
// screen is smaller than 640x480. Child dialogs (tab pages) use their parent's size.
static const UINT ID_W32S_SMALLGUI = 0x9F70;
static const UINT ID_W32S_DIRECTX = 0x9F71;   // Option > Use DirectX ([Win32s] DirectX, read at start-up)
static bool IsWin32s() { return (GetVersion() & 0x80000000UL) && LOBYTE(LOWORD(GetVersion())) == 3; }
static int smallGui = -1;
static WORD childPoints = 0;

static void IniPath(char* path)
{
	DWORD n = GetModuleFileNameA(NULL, path, MAX_PATH);
	while (n && path[n - 1] != '\\') --n;
	path[n] = 0;
	lstrcatA(path, "VNESK.INI");
}

bool W32sSmallGui()
{
	if (smallGui < 0) {
		char ini[MAX_PATH];
		IniPath(ini);
		bool small = GetSystemMetrics(SM_CXSCREEN) < 640 || GetSystemMetrics(SM_CYSCREEN) < 480;
		smallGui = GetPrivateProfileIntA("Win32s", "SmallGUI", small ? 1 : 0, ini) ? 1 : 0;
	}
	return smallGui == 1;
}

static void SetSmallGui(bool on)
{
	char ini[MAX_PATH];
	IniPath(ini);
	smallGui = on ? 1 : 0;
	WritePrivateProfileStringA("Win32s", "SmallGUI", on ? "1" : "0", ini);
}

static const WORD* SkipNameOrOrdinal(const WORD* p)
{
	if (*p == 0) return p + 1;
	if (*p == 0xFFFF) return p + 2;
	while (*p) ++p;
	return p + 1;
}

// Dialog base units (MapDialogRect of 4x8 dialog units) that dialogs with this font really get,
// measured with a hidden probe dialog: Win32s and Windows NT do not size dialogs the same way.
struct Units { int x, y; };

static BOOL CALLBACK ProbeProc(HWND, UINT, WPARAM, LPARAM) { return FALSE; }

static Units FontUnits(const WCHAR* face, WORD points)
{
	struct Cached { WCHAR face[32]; WORD points; Units units; };
	static Cached cache[8];
	static int cached = 0;
	for (int i = 0; i < cached; ++i)
		if (cache[i].points == points && !lstrcmpW(cache[i].face, face ? face : L"")) return cache[i].units;
	WORD probe[64];
	ZeroMemory(probe, sizeof(probe));
	DLGTEMPLATE* t = (DLGTEMPLATE*)probe;
	t->style = WS_POPUP | (face ? DS_SETFONT : 0);
	t->cx = 10; t->cy = 10;
	WORD* p = (WORD*)(t + 1);
	p += 3;   // no menu, default class, no title
	if (face) {
		*p++ = points;
		int n = lstrlenW(face);
		if (n > 31) n = 31;
		memcpy(p, face, n * sizeof(WCHAR));
		p += n + 1;
	}
	Units u = { 0, 0 };
	HWND w = CreateDialogIndirectParamA(GetModuleHandleA(NULL), (LPCDLGTEMPLATEA)probe, NULL, ProbeProc, 0);
	if (w) {
		RECT r = { 0, 0, 4, 8 };
		MapDialogRect(w, &r);
		u.x = r.right; u.y = r.bottom;
		DestroyWindow(w);
	}
	if (u.x <= 0 || u.y <= 0) { LONG b = GetDialogBaseUnits(); u.x = LOWORD(b); u.y = HIWORD(b); }
	if (cached < 8) {
		const WCHAR* from = face ? face : L"";
		int k = 0;
		for (; k < 31 && from[k]; ++k) cache[cached].face[k] = from[k];
		cache[cached].face[k] = 0;
		cache[cached].points = points;
		cache[cached].units = u;
		++cached;
	}
	return u;
}

struct SmallFont { const WCHAR* face; WORD points; const char* name; };
static const SmallFont smallFonts[] = { { L"MS Sans Serif", 8, "MS Sans Serif" }, { L"Small Fonts", 7, "Small Fonts" }, { L"Small Fonts", 6, "Small Fonts" }, { L"Small Fonts", 5, "Small Fonts" } };
static const int smallFontCount = sizeof(smallFonts) / sizeof(smallFonts[0]);

// Scale and font of the last top-level dialog, used for its child dialogs (tab pages).
static double parentScale = 0;
static int parentFont = -1;

static short Scaled(short v, double s) { return (short)(v * s + (v >= 0 ? 0.5 : -0.5)); }

// A copy of the dialog template laid out for 320x240: coordinates scaled (at least 0.6, the
// rest scrolls, see fit.cpp) and a smaller font. NULL: not small GUI, no template, DIALOGEX.
static BYTE* SmallTemplate(HINSTANCE instance, LPCSTR name)
{
	if (!W32sSmallGui()) return NULL;
	HRSRC info = FindResourceA(instance, name, (LPCSTR)RT_DIALOG);
	if (!info) return NULL;
	HGLOBAL handle = LoadResource(instance, info);
	const BYTE* source = handle ? (const BYTE*)LockResource(handle) : NULL;
	DWORD length = SizeofResource(instance, info);
	if (!source || length < sizeof(DLGTEMPLATE) || ((const WORD*)source)[1] == 0xFFFF) return NULL;
	const DLGTEMPLATE* t = (const DLGTEMPLATE*)source;
	const WORD* p = (const WORD*)(t + 1);
	p = SkipNameOrOrdinal(p);   // menu
	p = SkipNameOrOrdinal(p);   // class
	p = SkipNameOrOrdinal(p);   // title
	DWORD head = (DWORD)((const BYTE*)p - source);
	const WCHAR* oldFace = NULL;
	WORD oldPoints = 0;
	if (t->style & DS_SETFONT) { oldPoints = *p++; oldFace = (const WCHAR*)p; while (*p) ++p; ++p; }
	DWORD items = ((DWORD)((const BYTE*)p - source) + 3) & ~3;
	if (items > length) return NULL;
	Units old = FontUnits(oldFace, oldPoints);

	bool child = (t->style & WS_CHILD) && parentFont >= 0;
	double scale;
	int font;
	if (child) {
		scale = parentScale;
		font = parentFont;
	} else {
		int roomW = GetSystemMetrics(SM_CXSCREEN), roomH = GetSystemMetrics(SM_CYSCREEN);
		if (roomW > 320) roomW = 320;
		if (roomH > 240) roomH = 240;
		roomW -= 2 * GetSystemMetrics(SM_CXDLGFRAME);
		roomH -= GetSystemMetrics(SM_CYCAPTION) + 2 * GetSystemMetrics(SM_CYDLGFRAME);
		double w = t->cx * old.x / 4.0, h = t->cy * old.y / 8.0;
		scale = 1.0;
		if (w > roomW) scale = roomW / w;
		if (h > roomH && roomH / h < scale) scale = roomH / h;
		if (scale < 0.6) scale = 0.6;
		// The largest font whose characters are no wider than the scaled original ones.
		font = smallFontCount - 1;
		for (int i = 0; i < smallFontCount; ++i) {
			Units u = FontUnits(smallFonts[i].face, smallFonts[i].points);
			if (u.x <= old.x * scale + 0.25) { font = i; break; }
		}
		if (!(t->style & WS_CHILD)) { parentScale = scale; parentFont = font; }
	}
	Units now = FontUnits(smallFonts[font].face, smallFonts[font].points);
	double sx = scale * old.x / now.x, sy = scale * old.y / now.y;

	const WCHAR* face = smallFonts[font].face;
	DWORD faceBytes = (lstrlenW(face) + 1) * sizeof(WCHAR);
	DWORD start = (head + sizeof(WORD) + faceBytes + 3) & ~3;
	BYTE* copy = (BYTE*)LocalAlloc(LPTR, start + (length - items) + 4);
	if (!copy) return NULL;
	memcpy(copy, source, head);
	DLGTEMPLATE* nt = (DLGTEMPLATE*)copy;
	nt->style |= DS_SETFONT;
	nt->x = Scaled(nt->x, sx); nt->y = Scaled(nt->y, sy);
	nt->cx = Scaled(nt->cx, sx); nt->cy = Scaled(nt->cy, sy);
	*(WORD*)(copy + head) = smallFonts[font].points;
	memcpy(copy + head + sizeof(WORD), face, faceBytes);
	memcpy(copy + start, source + items, length - items);
	// Items: DLGITEMTEMPLATE, class, title, creation data size + data, each DWORD aligned.
	BYTE* item = copy + start;
	BYTE* end = copy + start + (length - items);
	for (int i = 0; i < nt->cdit && item + sizeof(DLGITEMTEMPLATE) <= end; ++i) {
		DLGITEMTEMPLATE* it = (DLGITEMTEMPLATE*)item;
		it->x = Scaled(it->x, sx); it->y = Scaled(it->y, sy);
		it->cx = Scaled(it->cx, sx); it->cy = Scaled(it->cy, sy);
		if (it->cx < 1) it->cx = 1;
		if (it->cy < 1) it->cy = 1;
		const WORD* q = (const WORD*)(it + 1);
		q = SkipNameOrOrdinal(q);
		q = SkipNameOrOrdinal(q);
		q = (const WORD*)((const BYTE*)(q + 1) + *q);
		item = copy + ((((const BYTE*)q - copy) + 3) & ~3);
	}
	W32sTrace("small GUI: dialog %lX %dx%d DLU (units %dx%d), scale %d%%, %s %u (units %dx%d)", (DWORD)name, t->cx, t->cy,
	          old.x, old.y, (int)(scale * 100), smallFonts[font].name, smallFonts[font].points, now.x, now.y);
	return copy;
}
static WNDPROC mainProc;

static LRESULT CALLBACK SmallGuiMainProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
	if (msg == WM_INITMENUPOPUP) {
		HMENU popup = (HMENU)wp;
		// The Option menu: the one with Emulator settings (ID_CFG_EMULATOR).
		if (GetMenuState(popup, 0x8200, MF_BYCOMMAND) != (UINT)-1) {
			if (GetMenuState(popup, ID_W32S_SMALLGUI, MF_BYCOMMAND) == (UINT)-1) {
				AppendMenuA(popup, MF_SEPARATOR, 0, NULL);
				AppendMenuA(popup, MF_STRING, ID_W32S_SMALLGUI, "Small GUI (320x240)");
				if (!IsWin32s()) AppendMenuA(popup, MF_STRING, ID_W32S_DIRECTX, "Use DirectX (after a restart)");
			}
			CheckMenuItem(popup, ID_W32S_SMALLGUI, MF_BYCOMMAND | (W32sSmallGui() ? MF_CHECKED : MF_UNCHECKED));
			if (!IsWin32s()) {
				char ini[MAX_PATH];
				IniPath(ini);
				CheckMenuItem(popup, ID_W32S_DIRECTX, MF_BYCOMMAND | (GetPrivateProfileIntA("Win32s", "DirectX", 1, ini) ? MF_CHECKED : MF_UNCHECKED));
			}
		}
	} else if (msg == WM_COMMAND && LOWORD(wp) == ID_W32S_DIRECTX) {
		char ini[MAX_PATH];
		IniPath(ini);
		bool on = !GetPrivateProfileIntA("Win32s", "DirectX", 1, ini);
		WritePrivateProfileStringA("Win32s", "DirectX", on ? "1" : "0", ini);
		MessageBoxA(w, on ? "DirectX will be used after VirtuaNES-K is restarted." : "GDI/WinG and waveOut will be used after VirtuaNES-K is restarted.", "VirtuaNES-K", MB_OK | MB_ICONINFORMATION);
		return 0;
	} else if (msg == WM_COMMAND && LOWORD(wp) == ID_W32S_SMALLGUI) {
		SetSmallGui(!W32sSmallGui());
		W32sTrace("small GUI: %s", W32sSmallGui() ? "on" : "off");
		return 0;
	}
	return CallWindowProcA(mainProc, w, msg, wp, lp);
}

void W32sSmallGuiInstall(HWND main)
{
	if (!main || mainProc) return;
	mainProc = (WNDPROC)SetWindowLongA(main, GWL_WNDPROC, (LONG)SmallGuiMainProc);
	W32sTrace("small GUI: %s", W32sSmallGui() ? "on" : "off");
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
	BYTE* small = SmallTemplate(instance, name);
	INT_PTR result = small ? DialogBoxIndirectParamA(instance, (LPCDLGTEMPLATEA)small, owner, proc, param) : real(instance, name, owner, proc, param);
	if (small) LocalFree(small);
	W32sTrace("DialogBoxParam %lX: %ld (error %lu)", (DWORD)name, (long)result, GetLastError());
	return result;
}

HWND WINAPI W32s_CreateDialogParamA(HINSTANCE instance, LPCSTR name, HWND owner, DLGPROC proc, LPARAM param)
{
	static CreateDialogParamProc real;
	if (!real) real = (CreateDialogParamProc)GetProcAddress(GetModuleHandleA("USER32.DLL"), "CreateDialogParamA");
	SetLastError(0);
	W32sRegisterControlsFor(instance);
	BYTE* small = SmallTemplate(instance, name);
	HWND result = small ? CreateDialogIndirectParamA(instance, (LPCDLGTEMPLATEA)small, owner, proc, param) : real(instance, name, owner, proc, param);
	if (small) LocalFree(small);
	W32sTrace("CreateDialogParam %lX instance %08lX: %08lX (error %lu)", (DWORD)name, (DWORD)instance, (DWORD)result, GetLastError());
	return result;
}

}
